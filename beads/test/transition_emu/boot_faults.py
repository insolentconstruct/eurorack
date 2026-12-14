#!/usr/bin/env python3
#
# Copyright 2026 Insolent Construct.
#
# Author: Insolent Construct (insolentconstruct@gmail.com)
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
# THE SOFTWARE.
#
# See http://creativecommons.org/licenses/MIT/ for more information.
#
# -----------------------------------------------------------------------------
#
# Boot an application ELF through startup faults and report the LED cue.
# The handoff starts with compare registers at zero, showing white.
#
#   boot_faults.py [--candidate] APP.elf OUT.json [CASE ...]
#   boot_faults.py --bootloader BOOTLOADER.elf OUT.json
#
# Report "runs" once SysTick writes the LEDs, "fault" on a CPU exception,
# or "hang" when the instruction budget runs out first.

import json
import struct
import sys

from elftools.elf.elffile import ELFFile

import transition_emu as te
from transition_emu import unicorn, A

FLASH_SR = {1: 0x52002010, 2: 0x52002110}
DBECCERR = 1 << 26
ADC1, ADC2, ADC3 = 0x40022000, 0x40022100, 0x58026000
# Converters that never calibrate, and the pots each one reads (ADC2 the
# direct ones, ADC3 the multiplexed ones).
FAILING_ADC = {'adc1_calibration': ADC1, 'adc2_calibration': ADC2,
               'adc3_calibration': ADC3}
ADC_POTS = {ADC2: range(7, 12), ADC3: range(0, 7)}
USART1_ISR = 0x40011000 + 0x1c
TIM1, TIM3, TIM4 = 0x40010000, 0x40000400, 0x40000800
SETTINGS, MIRROR = 0x081e0000, 0x081c0000
UPDATE_BLOCK_SIZE = 64 * 1024
FAULT_STACK = 0x2001f000
SCB_VTOR = 0xE000ED08
SCB_CCR = 0xE000ED14
BFHFNMIGN = 1 << 8
CASES = ('normal', 'normal_seed', 'cali_erased', 'cali_garbage',
         'settings_ecc', 'settings_ecc_seed', 'adc1_calibration',
         'adc2_calibration', 'adc3_calibration',
         'app_block', 'app_settings', 'fault_cue')


class BootImage(te.Image):

  def member_offsets(self, elf):
    # Only symbols are used; stock ELFs lack Drizzlet's members.
    return {'EngineTransition': {n + '_': 0 for n in te.TRANSITION_MEMBERS}}

  def settings_init(self):
    for name in ('_ZN5beads8Settings4InitEb', '_ZN5beads8Settings4InitEv'):
      if name in self.sym:
        with open(self.path, 'rb') as f:
          symbols = ELFFile(f).get_section_by_name('.symtab')
          symbol = symbols.get_symbol_by_name(name)[0]
          return self.address(name), symbol['st_size']
    raise RuntimeError('Settings::Init not in %s' % self.path)


def leds(m):
  """The LED frame from the timers' compare registers."""
  r, g, b = (255 - m.read(TIM1 + 0x34 + 4 * i, '<I')[0] for i in range(3))
  freeze, seed, vu = (m.read(TIM3 + 0x34 + 4 * i, '<I')[0] for i in range(3))
  assign = [m.read(TIM4 + 0x38 + 4 * i, '<I')[0] for i in range(3)]
  frame = {'quality': [r, g, b], 'freeze': freeze, 'seed': seed, 'vu': vu,
           'assign': assign}
  dark = not (freeze or seed or vu or any(assign))
  frame['white_only'] = dark and min(r, g, b) == 255
  return frame


class BootMachine(te.Machine):

  def boot(self, recovery=True):
    """As Machine.boot; the loop head may also be the DoEvents call."""
    uc = self.uc
    image = self.image
    main = image.address('main')
    init = image.address('_Z4Initv')
    do_events = image.address('_ZN5beads2Ui8DoEventsEv')
    code = bytes(uc.mem_read(main, 0x40))
    i, initialized = 0, False
    while i < len(code) and self.loop_head is None:
      n = te.thumb_length(code[i] | code[i + 1] << 8)
      target = self.bl_target(main + i, code[i:i + 4]) if n == 4 else None
      initialized = initialized or target == init
      if initialized and target == do_events:
        self.loop_head = main + i
      i += n
    if self.loop_head is None:
      raise RuntimeError('cannot locate the Ui::DoEvents loop head in main')
    uc.hook_add(unicorn.UC_HOOK_CODE, self.on_head, begin=self.loop_head,
                end=self.loop_head)
    sp, reset = struct.unpack('<II', uc.mem_read(
        image.address('g_pfnVectors'), 8))
    uc.reg_write(A.UC_ARM_REG_SP, sp)
    self.press('seed', recovery)
    n = self.run(reset & ~1, self.loop_head, 'boot')
    self.head = 0
    self.press('seed', False)
    self.irq_stack = (uc.reg_read(A.UC_ARM_REG_SP) - 0x40) & ~7
    return n


class Boot(object):

  def __init__(self, image, case, storage=None):
    self.m = BootMachine(image)
    self.image = image
    self.case = case
    self.fault = None
    self.adc_attempts = 0
    self.adc = FAILING_ADC.get(case)
    self.ecc_masked = 0
    uc = self.m.uc
    # The factory test's debug port: transmitter and receiver acknowledge.
    uc.hook_add(unicorn.UC_HOOK_MEM_READ, self.on_usart, begin=USART1_ISR,
                end=USART1_ISR + 3)
    if storage is not None and case != 'cali_erased':
      uc.mem_write(MIRROR, storage)
    if case == 'cali_garbage':
      # Calibration records that fail their checksums, here and in a mirror.
      for base in (SETTINGS, MIRROR):
        data = bytearray(uc.mem_read(base + 8, 1))
        uc.mem_write(base + 8, bytes([data[0] ^ 0x55]))
    for bank, sr in FLASH_SR.items():
      uc.hook_add(unicorn.UC_HOOK_MEM_WRITE, self.on_clear, begin=sr + 4,
                  end=sr + 7)
    if case.startswith('settings_ecc'):
      # A valid-looking header over a word with an uncorrectable ECC error.
      self.ecc = (SETTINGS, SETTINGS + 64)
      uc.hook_add(unicorn.UC_HOOK_MEM_READ, self.on_ecc, begin=self.ecc[0],
                  end=self.ecc[1] - 1)
    if self.adc:
      start = image.address('HAL_ADCEx_Calibration_Start')
      uc.hook_add(unicorn.UC_HOOK_CODE, self.on_calibration, begin=start,
                  end=start)
      # After the shared ADC model: ADCAL stays set once calibration failed.
      uc.hook_add(unicorn.UC_HOOK_MEM_READ, self.on_adc, begin=self.adc,
                  end=self.adc + 11)
    if case.startswith('app_'):
      # app_block: a 64 KB write block left erased (the updater stopped, or
      # its erase was skipped). app_settings: only Settings::Init erased.
      start, length = image.settings_init()
      if case == 'app_block':
        start &= ~(UPDATE_BLOCK_SIZE - 1)
        length = UPDATE_BLOCK_SIZE
      self.damage = (start, length)
      reset = image.address('Reset_Handler')
      self.damage_hook = uc.hook_add(unicorn.UC_HOOK_CODE, self.on_reset,
                                     begin=reset, end=reset)

  def on_reset(self, uc, address, size, user):
    # After main's loop head is located: the damage is in flash at reset.
    start, length = self.damage
    uc.mem_write(start, b'\xff' * length)
    uc.hook_del(self.damage_hook)

  def on_usart(self, uc, access, address, size, value, user):
    isr, = self.m.read(USART1_ISR, '<I')
    # TEACK and REACK, TXE and TC.
    self.m.write(USART1_ISR, '<I', isr | 3 << 21 | 0xc0)

  def on_clear(self, uc, access, address, size, value, user):
    # FLASH_CCRx: writing 1 clears the matching FLASH_SRx flag.
    flags, = self.m.read(address - 4, '<I')
    self.m.write(address - 4, '<I', flags & ~value)

  def on_ecc(self, uc, access, address, size, value, user):
    ccr, = self.m.read(SCB_CCR, '<I')
    if uc.reg_read(A.UC_ARM_REG_FAULTMASK) and ccr & BFHFNMIGN:
      sr = FLASH_SR[2 if address >= 0x08100000 else 1]
      flags, = self.m.read(sr, '<I')
      self.m.write(sr, '<I', flags | DBECCERR)
      self.m.write(address & ~3, '<I', 0x5a5aa5a5)
      self.ecc_masked += 1
    elif self.fault is None:
      self.fault = ('bus fault: ECC read', address,
                    uc.reg_read(A.UC_ARM_REG_PC))
      uc.emu_stop()

  def on_adc(self, uc, access, address, size, value, user):
    if self.adc_attempts:
      cr, = self.m.read(self.adc + 8, '<I')
      self.m.write(self.adc + 8, '<I', cr | 0x80000000)

  def on_calibration(self, uc, address, size, user):
    handle = uc.reg_read(A.UC_ARM_REG_R0)
    instance, = self.m.read(handle, '<I')
    if instance != self.adc:
      return
    # It never calibrates: the HAL times out with ADCAL still set.
    self.adc_attempts += 1
    cr, = self.m.read(self.adc + 8, '<I')
    self.m.write(self.adc + 8, '<I', cr | 0x80000000)
    uc.reg_write(A.UC_ARM_REG_R0, 1)
    uc.reg_write(A.UC_ARM_REG_PC, uc.reg_read(A.UC_ARM_REG_LR) | 1)
    if self.adc_attempts > 100:
      uc.emu_stop()

  def run(self):
    m = self.m
    result = {'case': self.case}
    seed = self.case in ('normal_seed', 'settings_ecc_seed', 'warm')
    try:
      m.boot(seed)
      result['outcome'] = 'running'
      # Before the first SysTick: what Ui::Init left.
      result['leds_at_ready'] = leds(m)
    except unicorn.UcError as e:
      self.fault = self.fault or ('cpu: %s' % e, None,
                                  m.uc.reg_read(A.UC_ARM_REG_PC))
    except RuntimeError as e:
      if not self.fault:
        result['outcome'] = 'hang'
        result['detail'] = str(e)
    if self.ecc_masked:
      result['ecc_masked'] = self.ecc_masked
    if self.adc_attempts and self.adc in ADC_POTS:
      result['adc_attempts'] = self.adc_attempts
      values = self.image.address('_ZN5beads7PotsAdc7values_E')
      pots = m.read(values, '<12H')
      result['pot_values'] = [pots[i] for i in ADC_POTS[self.adc]]
      if self.adc_attempts > 100:
        result['outcome'] = 'hang'
    elif self.adc_attempts:
      result['adc1_attempts'] = self.adc_attempts
      values = self.image.address('_ZN5beads5CvAdc7values_E')
      if result.get('outcome') == 'running':
        # Conversions as the audio callback starts them, ADCAL still set:
        # the HAL must refuse to start one (no ADSTART write to ADC1 CR).
        starts = []
        def on_cr(uc, access, address, size, value, user):
          if value & 4:
            starts.append(value)
        hook = m.uc.hook_add(unicorn.UC_HOOK_MEM_WRITE, on_cr,
                             begin=ADC1 + 8, end=ADC1 + 11)
        reader = self.image.address('cv_reader')
        for _ in range(8):
          m.call('_ZN5beads8CvReader4ReadEv', reader)
        m.uc.hook_del(hook)
        result['adc1_starts'] = len(starts)
        result['adcal_set'] = bool(m.read(ADC1 + 8, '<I')[0] & 0x80000000)
      result['cv_values'] = list(m.read(values, '<6H'))
      if self.adc_attempts > 100:
        result['outcome'] = 'hang'
    if self.fault:
      reason, address, pc = self.fault
      result['outcome'] = 'fault'
      result['detail'] = '%s at %s, pc %08x' % (
          reason, '%08x' % address if address is not None else '-', pc)
      if self.case.startswith('app_'):
        result['damage'] = '%08x+%x' % self.damage
        result['handler'] = '%08x' % self.image.address('HardFault_Handler')
      result['boot_stage'] = self.stage()
      self.handler('HardFault_Handler')
      result['vector_ok'] = self.vector_ok
      if self.case.startswith('app_'):
        result['app_vectors_active'] = self.app_vectors_active
    elif result.get('outcome') == 'running':
      result['ready'] = bool(m.read(self.image.address('ready'), '<B')[0])
      # The UI pass must write the LED timers' compare registers.
      writes = []
      def on_compare(uc, access, address, size, value, user):
        writes.append(address)
      hooks = [m.uc.hook_add(unicorn.UC_HOOK_MEM_WRITE, on_compare,
                             begin=base + 0x34, end=base + 0x43)
               for base in (TIM1, TIM3, TIM4)]
      passes = []
      for _ in range(4):
        before = len(writes)
        m.call('SysTick_Handler')
        passes.append(len(writes) - before)
      for hook in hooks:
        m.uc.hook_del(hook)
      result['led_writes'] = passes
      result['boot_stage'] = self.stage()
      updated = all(passes)
      result['outcome'] = 'runs' if result['ready'] and updated else \
          'not ready' if not result['ready'] else 'no LED update'
    result['leds'] = leds(m)
    return result

  def stage(self):
    if 'boot_stage' in self.image.sym:
      return m_read(self.m, self.image.address('boot_stage'))
    return None

  def handler(self, name):
    """Enters HardFault through the application's vector table (VTOR) for a
    short while; a handler that faults again leaves the frame it reached."""
    m = self.m
    # Before System::Init sets VTOR, a fault takes the updater's handler.
    vtor, = m.read(SCB_VTOR, '<I')
    self.app_vectors_active = vtor == self.image.address('g_pfnVectors')
    self.vector_ok = self.app_vectors_active
    if not self.vector_ok:
      return
    vector, = m.read(vtor + 12, '<I')
    # A Thumb handler: bit 0 set, as the core requires.
    self.vector_ok = vector == self.image.address(name) | 1
    if not self.vector_ok:
      return  # The core would lock up: the frame stays as it was.
    m.uc.reg_write(A.UC_ARM_REG_SP, FAULT_STACK)
    m.uc.reg_write(A.UC_ARM_REG_LR, te.STOP | 1)
    m.limit = m.count + 200000
    try:
      m.uc.emu_start(vector | 1, te.STOP)
    except unicorn.UcError:
      pass


def m_read(m, address):
  return m.read(address, '<B')[0]


def fault_cue(image):
  """The fault handler at each boot stage, on its own."""
  result = {'case': 'fault_cue', 'stages': []}
  if 'boot_stage' not in image.sym:
    result['outcome'] = 'no cue'
    b = Boot(image, 'normal')
    b.m.write(SCB_VTOR, '<I', image.address('g_pfnVectors'))
    b.handler('HardFault_Handler')
    result['leds'] = leds(b.m)
    return result
  ok = True
  for stage in range(4):
    b = Boot(image, 'normal')
    b.m.write(SCB_VTOR, '<I', image.address('g_pfnVectors'))
    b.m.write(image.address('boot_stage'), '<B', stage)
    # FREEZE, SEED, the meter and the mix LEDs lit: the cue must clear them.
    for i in range(3):
      b.m.write(TIM3 + 0x34 + 4 * i, '<I', 255)
      b.m.write(TIM4 + 0x38 + 4 * i, '<I', 100)  # Neither lit nor off.
    b.handler('HardFault_Handler')
    frame = leds(b.m)
    expected = [191 if i < stage else 0 for i in range(3)]
    ok = ok and b.vector_ok and frame['quality'] == [255, 0, 0] and \
        not (frame['freeze'] or frame['seed'] or frame['vu']) and \
        frame['assign'] == expected
    result['stages'].append(frame)
  result['outcome'] = 'cue' if ok else 'wrong cue'
  return result


def bootloader(path):
  """The updater's normal start (FREEZE released) up to its jump."""
  image = BootImage(path)
  m = te.Machine(image)
  marks = {}
  ready = image.address('ready')
  def on_ready(uc, access, address, size, value, user):
    if value:  # Not the reset handler's .bss clear.
      marks.setdefault('ready', m.count)
  m.uc.hook_add(unicorn.UC_HOOK_MEM_WRITE, on_ready, begin=ready, end=ready)
  jump = image.address('_ZN6stmlib6JumpToEm')
  sp, reset = struct.unpack('<II', m.uc.mem_read(
      image.address('g_pfnVectors'), 8))
  m.uc.reg_write(A.UC_ARM_REG_SP, sp)
  m.run(reset & ~1, jump, 'bootloader')
  frame = leds(m)
  return {'instructions_to_ready': marks.get('ready'),
          'instructions_ready_to_jump': m.count - marks.get('ready', 0),
          'get_tick_calls': m.read(image.address('uwTick'), '<I')[0],
          'leds_at_jump': frame}


def candidate_ok(results):
  """What a fixed firmware must show: bounded ADC calibrations that start
  the module, and the cue at every stage and on app-handled faults."""
  ok = sorted(r['case'] for r in results) == sorted(CASES)
  for r in results:
    if r['case'] == 'adc1_calibration':
      ok = ok and r['outcome'] == 'runs' and r.get('adc1_attempts') == 3 and \
          r.get('cv_values') == [32768] * 6 and r.get('adcal_set') and \
          r.get('adc1_starts') == 0
    elif r['case'] in ('adc2_calibration', 'adc3_calibration'):
      # The converter's pots hold mid-scale.
      ok = ok and r['outcome'] == 'runs' and r.get('adc_attempts') == 3 and \
          set(r.get('pot_values', [])) == {32768}
    elif r['case'] == 'fault_cue':
      ok = ok and r['outcome'] == 'cue'
    elif r['case'] in ('app_block', 'app_settings'):
      if r['case'] == 'app_block' and r.get('app_vectors_active') is False:
        # The erased block can also contain System::Init, which sets VTOR.
        ok = ok and r['outcome'] == 'fault' and r['leds']['white_only']
        continue
      stage = 1 if r['case'] == 'app_settings' else r.get('boot_stage')
      ok = ok and stage in (0, 1, 2, 3) and r['outcome'] == 'fault' and \
          r.get('vector_ok') and \
          r.get('boot_stage') == stage and \
          r['leds']['quality'] == [255, 0, 0] and \
          not (r['leds']['freeze'] or r['leds']['seed'] or r['leds']['vu']) and \
          r['leds']['assign'] == [191 if i < stage else 0 for i in range(3)]
    elif r['case'] in ('normal', 'normal_seed', 'settings_ecc',
                       'settings_ecc_seed'):
      ok = ok and r['outcome'] == 'runs' and r.get('boot_stage') == 3
      # Ui::Init cleared the updater's white before the first SysTick.
      ok = ok and r['leds_at_ready']['quality'] == [0, 0, 0]
      if r['case'].startswith('settings_ecc'):
        ok = ok and r.get('ecc_masked', 0) > 0
  return ok


def main(argv):
  if '--candidate' in argv and '--bootloader' in argv:
    raise SystemExit('--candidate checks an application, not --bootloader')
  candidate = argv[:1] == ['--candidate']
  if candidate:
    argv = argv[1:]
  if argv[:1] == ['--bootloader']:
    if len(argv) != 3:
      raise SystemExit('usage: boot_faults.py --bootloader ELF OUT.json')
    json.dump(bootloader(argv[1]), open(argv[2], 'w'), indent=1)
    print(open(argv[2]).read())
    return 0
  image = BootImage(argv[0])
  # Saved calibration and settings, as a first start with SEED held writes.
  warm = Boot(image, 'warm')
  w = warm.run()
  assert w['outcome'] == 'runs', w
  storage = bytes(warm.m.uc.mem_read(MIRROR, 0x40000))
  results = []
  for case in argv[2:] or CASES:
    if case == 'fault_cue':
      r = fault_cue(image)
    else:
      r = Boot(image, case, storage).run()
    print(json.dumps(r))
    results.append(r)
  json.dump({'elf': image.sha256, 'results': results}, open(argv[1], 'w'),
            indent=1)
  if any(r['outcome'] == 'wrong cue' for r in results):
    return 1
  if 'boot_stage' not in image.sym and any(
      r['outcome'] != 'fault' or not r['leds']['white_only']
      for r in results if r['case'].startswith('app_')):
    return 1
  return 0 if not candidate or candidate_ok(results) else 1


if __name__ == '__main__':
  sys.exit(main(sys.argv[1:]))
