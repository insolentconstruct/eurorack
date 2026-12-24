#!/usr/bin/env python3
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
# Firmware mutation checks in a disposable host test copy: each recorded bug
# fix or optimization is broken in turn and the named test must fail.

import json
import pathlib
import re
import resource
import shutil
import subprocess
import sys
import tempfile
import time

resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
root = pathlib.Path.cwd()
# (test, suite, file, text, replacement): breaking the text must make the
# named test fail. Tuples of equal length in the last three give several edits.
cases = [
  # #33: frozen delay slices stay inside the recording and at least one sample.
  ('TestFrozenSliceBoundarySelection', 'delay', 'beads/dsp/delay_controller.cc',
    'CONSTRAIN(slice_duration, 1, max_delay_);',
    'CONSTRAIN(slice_duration, 0, max_delay_);'),
  # #57: the idle counter saturates.
  ('TestHermiteRawMatchesScaled', 'delay', 'beads/dsp/delay_line.h',
    'const int32_t b_neg = w + a;',
    'const int32_t b_neg = w + a + 1;'),
  ('TestHermiteRawMatchesScaled', 'delay', 'beads/dsp/delay_line.h',
    'result.l = result.r = i ? odd : even;',
    'result.l = result.r = even;'),
  ('TestTapShapeMatchesStock', 'delay', 'beads/dsp/delay_controller.h',
    'shape->slope_down = 1.0f / (1.0f - shape->pw);',
    'shape->slope_down = 1.0f / shape->pw;'),
  ('TestTapShapeMatchesStock', 'delay', 'beads/dsp/delay_controller.h',
    'phase_, shape.pw, shape.slope_up, shape.slope_down);',
    'phase_, shape.pw, shape.slope_down, shape.slope_up);'),
  ('TestClockIdleCounter', 'delay', 'beads/dsp/delay_clock.cc',
    '  if (next_interval_ >= max_interval_) {\n'
    '    next_interval_ = max_interval_;\n'
    '  }\n',
    ''),
  # #36: backups are ordered, checked and never half-valid.
  # Header-sector-first and clearing the stale flag each protect an old stock
  # backup against an interrupted replacement: only both together are visible.
  ('TestPowerLoss', 'backup',
    ('beads/background_buffer_backup.cc', 'beads/background_buffer_backup.cc'),
    ('const uint32_t sector = kNumSectors - remaining_sectors_;',
     'SaveThaw();  // Stale: its backup was not loaded at boot.'),
    ('const uint32_t sector = remaining_sectors_ - 1;',
     '(void)0;  // Stale: its backup was not loaded at boot.')),
  ('TestSettingsSaves', 'backup', 'beads/background_buffer_backup.cc',
    '    HAL_FLASH_Unlock();  // A settings save may have locked it.\n',
    ''),
  ('TestStock', 'backup', 'beads/background_buffer_backup.cc',
    '      header.write_ptr >= kMaxDelay[header.media] << header.mono) {',
    '      header.write_ptr > kMaxDelay[header.media] << header.mono) {'),
  ('TestStock', 'backup', 'beads/background_buffer_backup.cc',
    '      header.write_ptr < 0 ||',
    '      false ||'),
  ('TestStock', 'backup', 'beads/background_buffer_backup.cc',
    '      header.mono > 1 ||',
    '      header.mono > 2 ||'),
  ('TestCorruption', 'backup', 'beads/background_buffer_backup.cc',
    '  return crc32(crc, &h, sizeof(h)) == header.crc;',
    '  return crc32(crc, &h, sizeof(h)) == header.crc || true;'),
  ('TestFormat', 'backup', 'beads/background_buffer_backup.cc',
    '  h.crc = 0;',
    '  h.crc = 0; h.write_ptr = 0;'),
  ('TestFormat', 'backup', 'beads/background_buffer_backup.cc',
    'i < kDelayBufferSizeBits / 8; i += sizeof(block)) {',
    'i < kDelayBufferSizeBits / 16; i += sizeof(block)) {'),
  ('TestFormat', 'backup', 'beads/background_buffer_backup.cc',
    '      header.crc = crc32(crc_, &header, sizeof(header));',
    '      header.crc = crc_;'),
  ('TestStock', 'backup', 'beads/background_buffer_backup.cc',
    '  if (header.crc_tag != kCrcTag) {\n'
    '    return true;',
    '  if (header.crc_tag != kCrcTag) {\n'
    '    return false;'),
  # #56, #476: every backup backs off; a long thaw resets the wait.
  ('TestFreezeDeadlineAndCancel', 'backup', 'beads/background_buffer_backup.cc',
    'kBackupDelay = 10000;',
    'kBackupDelay = 9999;'),
  ('TestModulatedFreeze', 'backup', 'beads/background_buffer_backup.cc',
    '(now - freeze_start_time_) >= backup_delay_',
    '(now - freeze_start_time_) >= kBackupDelay'),
  ('TestBackupBackoff', 'backup', 'beads/background_buffer_backup.cc',
    'kMaxBackupDelay = 320000',
    'kMaxBackupDelay = 640000'),
  ('TestBackupCompletionBackoff', 'backup', 'beads/background_buffer_backup.cc',
    '    commit_pending_ = false;\n  } else {',
    '    commit_pending_ = false;\n    backup_delay_ = kBackupDelay;\n  } else {'),
  ('TestSlowFreezeCycles', 'backup', 'beads/background_buffer_backup.cc',
    '    commit_pending_ = false;\n  } else {',
    '    commit_pending_ = false;\n    save_started_ = false;\n    backup_delay_ = kBackupDelay;\n  } else {'),
  ('TestBackupThawReset', 'backup', 'beads/background_buffer_backup.cc',
    'kBackupResetDelay = 60000',
    'kBackupResetDelay = 59000'),
  ('TestBackupEarlyCancel', 'backup', 'beads/background_buffer_backup.cc',
    '    if (save_started_) {',
    '    if (freeze_state_) {'),
  ('TestBackupClockWrap', 'backup', 'beads/background_buffer_backup.cc',
    '(now - freeze_start_time_) >= backup_delay_',
    'now >= freeze_start_time_ + backup_delay_'),
  ('TestBackupRestoredThaw', 'backup', 'beads/background_buffer_backup.cc',
    '    if (freeze_state_) {',
    '    if (freeze_state_ && save_started_) {'),
  ('TestBackupRetry', 'backup', 'beads/background_buffer_backup.cc',
    'retry_count_ < kMaxBackupRetries &&\n      !settings_->write_locked()',
    'false'),
  ('TestBackupRetryLimit', 'backup', 'beads/background_buffer_backup.cc',
    '>= (kBackupDelay << retry_count_)',
    '>= kBackupDelay'),
  ('TestBackupRetryLimit', 'backup', 'beads/background_buffer_backup.cc',
    'kMaxBackupRetries = 3;',
    'kMaxBackupRetries = 4;'),
  ('TestBackupRetryThaw', 'backup', 'beads/background_buffer_backup.cc',
    '    retry_count_ = 0;\n    retry_pending_ = false;',
    '    retry_count_ = 0;'),
  ('TestBackupRetryThaw', 'backup', 'beads/background_buffer_backup.cc',
    '    retry_count_ = 0;\n    retry_pending_ = false;',
    '    retry_pending_ = false;'),
  ('TestBackupRetryStateSave', 'backup', 'beads/background_buffer_backup.cc',
    '      if (commit_pending_) {',
    '      if (false) {'),
  ('TestBackupRetryStateExhausted', 'backup', 'beads/background_buffer_backup.cc',
    '    settings_->mutable_state()->frozen = false;',
    ''),
  # #35: the wavetable ends with a duplicated guard row.
  ('TestGuardRow', 'wavetable', 'beads/resources.cc', None, None),
  # Synth grains computed in pairs mix each grain's own sample.
  ('TestSynthGrainPairs', 'wavetable',
    'beads/dsp/wavetable_granular_player.h',
    'b->Mix(sample_b, out);',
    'b->Mix(sample_a, out);'),
  # Grains are summed locally and added once: both channels (the audio
  # reference comparison does not reach this path).
  ('TestDryWetEndpoints', 'mix', 'beads/dsp/delay_granular_player.h',
    '    *out += sum;',
    '    out->l += sum.l;'),
  # #149: settings saves check every flash operation and only program erased
  # flash.
  ('TestStaleErrorFlag', 'storage', 'beads/settings_storage.h',
    '      ClearErrors();\n      FLASH_EraseInitTypeDef',
    '      FLASH_EraseInitTypeDef'),
  ('TestStaleErrorFlag', 'storage', 'beads/settings_storage.h',
    '      ClearErrors();\n      if (HAL_FLASH_Program(',
    '      if (HAL_FLASH_Program('),
  ('TestNonBlankSlot', 'storage', 'beads/settings_storage.h',
    '      if (!Flash::IsBlank(address, BLOCK_SIZE)) {\n        return false;\n      }\n',
    ''),
  ('TestFailedProgram', 'storage', 'beads/settings_storage.h',
    'const int kFlashAttempts = 3;',
    'const int kFlashAttempts = 1;'),
  ('TestNonBlankSlot', 'storage', 'beads/settings_storage.h',
    '      if (WriteChunk(address, state_data_)) {',
    '      WriteChunk(address, state_data_);\n'
    '      if (true) {'),
  # #148: the boot guard (masked reads, calibration mirror, write lock, SEED
  # repair, storage warning) and damaged frozen buffers; #165: no flash
  # writes on a low supply.
  ('TestLowSupply', 'storage', 'beads/settings.cc',
    '  Flash::Init();  // Every write checks the supply from here on.',
    '  // Every write checks the supply from here on.'),
  ('TestLowSupply', 'storage', 'beads/drivers/flash.h',
    '    MODIFY_REG(PWR->CR1, PWR_CR1_PLS, PWR_CR1_PLS_LEV6);',
    '    MODIFY_REG(PWR->CR1, PWR_CR1_PLS, PWR_CR1_PLS);'),
  ('TestLowSupply', 'storage', 'beads/drivers/flash.h',
    '    MODIFY_REG(PWR->CR1, PWR_CR1_PLS, PWR_CR1_PLS_LEV6);',
    '    PWR->CR1 = PWR_CR1_PLS_LEV6;'),
  ('TestLowSupply', 'storage', 'beads/drivers/flash.h',
    '    return READ_BIT(PWR->CSR1, PWR_CSR1_PVDO);',
    '    return false;'),
  ('TestLowSupply', 'storage', 'beads/settings_storage.h',
    '    if (supply_refused_) {\n'
    '      return false;  // Kept in RAM; the next save writes it.\n'
    '    }\n',
    ''),
  ('TestSupplyDrop', 'storage', 'beads/settings_storage.h',
    '      if (Flash::SupplyLow()) {\n'
    '        supply_refused_ = true;\n'
    '        return false;\n'
    '      }\n'
    '      ClearErrors();\n'
    '      FLASH_EraseInitTypeDef',
    '      ClearErrors();\n'
    '      FLASH_EraseInitTypeDef'),
  ('TestSupplyDrop', 'storage', 'beads/settings_storage.h',
    '      if (Flash::SupplyLow()) {\n'
    '        supply_refused_ = true;\n'
    '        return false;\n'
    '      }\n'
    '      ClearErrors();\n'
    '      if (HAL_FLASH_Program(',
    '      ClearErrors();\n'
    '      if (HAL_FLASH_Program('),
  ('TestLowSupplyBackup', 'backup', 'beads/background_buffer_backup.cc',
    '    if (Flash::SupplyLow()) {\n'
    '      return false;\n'
    '    }\n',
    ''),
  ('TestLowSupplyBackup', 'backup', 'beads/background_buffer_backup.cc',
    '    if (Flash::SupplyLow()) {\n'
    '      ScheduleRetry();\n'
    '      return;\n'
    '    }\n',
    ''),
  ('TestSupplyDropBackup', 'backup', 'beads/background_buffer_backup.cc',
    '      if (Flash::SupplyLow()) {\n'
    '        ScheduleRetry();\n'
    '        return;\n'
    '      }\n',
    ''),
  ('TestMaskedReader', 'storage', 'beads/drivers/flash.h',
    '      SCB->CFSR = SCB_CFSR_PRECISERR_Msk | SCB_CFSR_BFARVALID_Msk;',
    '      SCB->CFSR = SCB_CFSR_PRECISERR_Msk;'),
  ('TestMaskedReader', 'storage', 'beads/drivers/flash.h',
    '      SCB->CFSR = SCB_CFSR_PRECISERR_Msk | SCB_CFSR_BFARVALID_Msk;\n'
    '      __DSB();\n'
    '    }\n'
    '    __set_FAULTMASK(faultmask);',
    '      __DSB();\n'
    '    }\n'
    '    __set_FAULTMASK(faultmask);\n'
    '    if (!clean) {\n'
    '      SCB->CFSR = SCB_CFSR_PRECISERR_Msk | SCB_CFSR_BFARVALID_Msk;\n'
    '    }'),
  ('TestMaskedReader', 'storage', 'beads/drivers/flash.h',
    '    __set_FAULTMASK(1);',
    '    __set_FAULTMASK(0);'),
  ('TestMaskedReader', 'storage', 'beads/drivers/flash.h',
    '    SCB->CCR = ccr | SCB_CCR_BFHFNMIGN_Msk;',
    '    SCB->CCR = ccr;'),
  ('TestMaskedReader', 'storage', 'beads/drivers/flash.h',
    '    __set_FAULTMASK(faultmask);',
    '    __set_FAULTMASK(0 * faultmask);'),
  ('TestMaskedReader', 'storage', 'beads/drivers/flash.h',
    '    SCB->CCR = ccr;\n    __DSB();',
    '    __DSB();'),
  ('TestMaskedReader', 'storage', 'beads/drivers/flash.h',
    '    __HAL_FLASH_CLEAR_FLAG_BANK2(FLASH_FLAG_DBECCERR_BANK2);\n    // With',
    '    // With'),
  ('TestMaskedReader', 'storage', 'beads/drivers/flash.h',
    '      // Keep the undefined words out of the cache.\n'
    '      Invalidate(address, size);',
    '      // Keep the undefined words out of the cache.'),
  # Masked reads copy bytes: a word store needs an aligned destination.
  ('TestReadIntoRecords', 'storage', 'beads/drivers/flash.h',
    '      memcpy(bytes, &word, sizeof(word));',
    '      *reinterpret_cast<uint32_t*>(bytes) = word;'),
  # #317: a usable mirror is erased only with a usable calibration beside it.
  ('TestMirrorOnlyCopy', 'storage', 'beads/settings_storage.h',
    '      if (!SectorUsable(mirror)) {',
    '    if (false) {'),
  ('TestCalibrationLost', 'storage', 'beads/settings_storage.h',
    '    if (calibration != CHUNK_VALID) {\n      return STORAGE_CALIBRATION_LOST;',
    '    if (calibration == CHUNK_UNREADABLE) {\n      return STORAGE_CALIBRATION_LOST;'),
  ('TestBlankSector', 'storage', 'beads/settings_storage.h',
    '        return STORAGE_RESTORED;',
    '        return STORAGE_NEW;'),
  ('TestBlankSector', 'storage', 'beads/settings_storage.h',
    '          ? STORAGE_NEW\n          : STORAGE_DAMAGED;',
    '          ? STORAGE_NEW\n          : STORAGE_NEW;'),
  ('TestStateTerminator', 'storage', 'beads/settings_storage.h',
    '      if (ReadChunk(chunk_address(index), state_data) != CHUNK_VALID) {',
    '      if (ReadChunk(chunk_address(index), state_data) == CHUNK_INVALID) {'),
  ('TestCalibrationWithoutState', 'storage', 'beads/settings_storage.h',
    '      // Rewritten, then the power went before the first state.\n'
    '      return STORAGE_RESTORED;',
    '      // Rewritten, then the power went before the first state.\n'
    '      return STORAGE_NEW;'),
  ('TestWriteLock', 'storage', 'beads/settings_storage.h',
    '  void Lock() {\n    locked_ = true;',
    '  void Lock() {\n    locked_ = false;'),
  ('TestWriteLock', 'storage', 'beads/settings_storage.h',
    '  bool EraseSector(uint32_t index, uint32_t address) {\n    if (locked_) {',
    '  bool EraseSector(uint32_t index, uint32_t address) {\n    if (false) {'),
  ('TestWriteLock', 'storage', 'beads/settings_storage.h',
    '  bool ProgramWord(uint32_t address, const uint8_t* buffer) {\n'
    '    if (locked_) {',
    '  bool ProgramWord(uint32_t address, const uint8_t* buffer) {\n'
    '    if (false) {'),
  ('TestMirrorWrites', 'storage', 'beads/settings_storage.h',
    '      erase_params.Sector = index % 8;  // Within its bank.',
    '      erase_params.Sector = index;  // Within its bank.'),
  ('TestInterruptedRewrite', 'storage', 'beads/settings_storage.h',
    '    bool saved = MirrorPersistentData(\n        &mirror_read_only, reset_calibration);',
    '    mirror_read_only = false;\n    bool saved = true;'),
  ('TestMirrorWrites', 'storage', 'beads/settings_storage.h',
    '    if (valid && SameStoredCalibration(mirror, *persistent_data_)) {',
    '    if (false) {'),
  ('TestMirrorWrites', 'storage', 'beads/settings_storage.h',
    '        WriteChunk(address, &data) && \\',
    '        true && \\'),
  ('TestRepair', 'storage', 'beads/settings_storage.h',
    '    locked_ = false;\n    const bool saved = RewriteSector(false, true);',
    '    const bool saved = RewriteSector(false, true);'),
  ('TestRepairFailures', 'storage', 'beads/settings_storage.h',
    '    return !locked_;\n  }',
    '    return true;\n  }'),
  ('TestCalibrationFromMirror', 'storage', 'beads/settings.cc',
    '  const bool implausible = calibration_valid &&',
    '  const bool implausible = false &&'),
  ('TestCalibrationWithoutState', 'storage', 'beads/settings.cc',
    '  if (status == STORAGE_RESTORED) {\n    if (recovery_mode)',
    '  if (false) {\n    if (recovery_mode)'),
  ('TestRetriedBufferErase', 'backup', 'beads/background_buffer_backup.cc',
    '    if (!EraseBufferSector(sector, kFlashAttempts)) {',
    '    if (!EraseBufferSector(sector, 1)) {'),
  ('TestCalibrationLost', 'storage', 'beads/settings.cc',
    '      CalibrationPlausible(mirror, factory_) &&',
    '      true &&'),
  # A calibration out of range is the module's own where stock and this
  # firmware's saves leave it; any other mirror keeps storage locked.
  ('TestStoredCalibrationBits', 'storage', 'beads/settings.cc',
    'if (!scale_exponent || scale_exponent == 0xff || offset_exponent == 0xff) {',
    'if (!scale_exponent || scale_exponent == 0xff || !offset_exponent ||\n'
    '        offset_exponent == 0xff) {'),
  ('TestStoredCalibrationBits', 'storage', 'beads/settings.cc',
    'if (!scale_exponent || scale_exponent == 0xff || offset_exponent == 0xff) {',
    'if (!(bits[0] << 1) || scale_exponent == 0xff || offset_exponent == 0xff) {'),
  ('TestUnusableCalibrationWithoutMirror', 'storage', 'beads/settings.cc',
    'if (!scale_exponent || scale_exponent == 0xff || offset_exponent == 0xff) {',
    'if (!scale_exponent || offset_exponent == 0xff) {'),
  ('TestUnusableCalibrationWithoutMirror', 'storage', 'beads/settings.cc',
    'if (!scale_exponent || scale_exponent == 0xff || offset_exponent == 0xff) {',
    'if (!scale_exponent || scale_exponent == 0xff || offset_exponent == 0x100) {'),
  ('TestStockCalibrationOutOfRange', 'storage', 'beads/settings.cc',
    '    if (!chunk_storage_.ReadSaneCalibration(&persistent_data_)) {',
    '    if (true) {'),
  ('TestOutOfRangeLocked', 'storage', 'beads/settings_storage.h',
    '        !SameStoredCalibration(mirror, *persistent_data)) {',
    '        !mirror.SameCalibration(*persistent_data)) {'),
  ('TestOutOfRangeLocked', 'storage', 'beads/settings_storage.h',
    '    } else if (mirrored && \\\n',
    '    } else if (false && \\\n'),
  ('TestUnusableCalibrationWithoutMirror', 'storage', 'beads/settings_storage.h',
    '    return Sane(*persistent_data) && !Usable(*persistent_data);\n',
    '    return !Usable(*persistent_data);\n'),
  ('TestOutOfRangeOnlyMirror', 'storage', 'beads/settings_storage.h',
    '      *persistent_data = mirror;\n    } else',
    '      return false;\n    } else'),
  ('TestOutOfRangePowerUp', 'storage', 'beads/settings.cc',
    '    } else if (lost) {\n      status = STORAGE_RESTORED;',
    '    } else if (lost) {\n      status = STORAGE_OK;'),
  ('TestOutOfRangePowerUp', 'storage', 'beads/settings.cc',
    '      chunk_storage_.Usable(persistent_data_) || \\\n',
    '      true || \\\n'),
  ('TestOutOfRangePowerUp', 'storage', 'beads/settings.cc',
    '      !chunk_storage_.ReadCalibration(&stored);',
    '      chunk_storage_.ReadCalibration(&stored);'),
  ('TestOutOfRangePowerUp', 'storage', 'beads/settings.cc',
    '  const bool rewrite = recovery_mode || \\\n',
    '  const bool rewrite = \\\n'),
  ('TestOutOfRangePowerUp', 'storage', 'beads/settings.cc',
    '      if (rewrite && unreadable) {',
    '      if (unreadable) {'),
  ('TestOutOfRangePowerUp', 'storage', 'beads/settings.cc',
    '      if (rewrite && unreadable) {\n'
    '        chunk_storage_.RewriteKeepingState();\n      } else {',
    '      if (rewrite && unreadable) {\n'
    '        chunk_storage_.RewriteKeepingState();\n      } else if (rewrite) {'),
  ('TestOutOfRangePowerUp', 'storage', 'beads/settings_storage.h',
    '    if (valid && Sane(mirror)) {',
    '    if (valid && Usable(mirror)) {'),
  ('TestOutOfRangeLocked', 'storage', 'beads/settings_storage.h',
    '        (!Usable(mirror) || (Usable(data) &&',
    '        ((Usable(data) &&'),
  ('TestStockCalibrationOutOfRange', 'storage', 'beads/settings.cc',
    '    if (chunk_storage_.Usable(durable)) {',
    '    if (true) {'),
  ('TestStockCalibrationOutOfRange', 'storage', 'beads/settings.cc',
    ' ||\n      chunk_storage_.ReadSaneCalibration(data);',
    ';'),
  ('TestCalibrationSaveRefusal', 'storage', 'beads/settings.cc',
    '  return chunk_storage_.SavePersistentData();',
    '  chunk_storage_.SavePersistentData();\n  return true;'),
  ('TestCalibrationSavePrecedence', 'storage', 'beads/calibrator.h',
    '    Publish(settings_->ReadPersistentData(&durable) ?',
    '    Publish(false ?'),
  # Locking beside an unreadable mirror would lock after one cut.
  ('TestFirstMirrorWriteCut', 'storage', 'beads/settings_storage.h',
    '    const bool mirrored = ReadMirror(&mirror);\n',
    '    const bool mirrored = ReadMirror(&mirror);\n'
    '    if (ReadChunk(MIRROR_BASE, &mirror) == CHUNK_UNREADABLE) {\n'
    '      return false;\n    }\n'),
  ('TestFailedRecalibrationKeepsRecord', 'storage', 'beads/calibrator.h',
    '    *settings_->mutable_persistent_data() = data;',
    '    *settings_->mutable_persistent_data() = data;\n'
    '    if (settings_->CalibrationPlausible(data)) {\n'
    '      settings_->mutable_persistent_data()->padding[0] = 0;\n    }'),
  ('TestFailedRecalibrationKeepsRecord', 'storage', 'beads/calibrator.h',
    '    *settings_->mutable_persistent_data() = data;',
    '    std::copy(&data.adc_calibration[0],\n'
    '        &data.adc_calibration[CV_ADC_CHANNEL_LAST],\n'
    '        settings_->mutable_persistent_data()->adc_calibration);'),
  ('TestCalibrationSavePrecedence', 'storage', 'beads/settings.cc',
    '  return ReadPreferredMirror(valid, data) ||',
    '  return (!valid && ReadPreferredMirror(valid, data)) ||'),
  # Exact factory values in the settings sector give way to a usable mirror.
  ('TestFactoryCalibrationGuard', 'storage', 'beads/settings.cc',
    '  const bool factory_values = calibration_valid &&',
    '  const bool factory_values = false &&'),
  ('TestFactoryCalibrationGuard', 'storage', 'beads/settings.cc',
    '      (!factory_values || !mirror.SameCalibration(factory_))',
    '      (true || !mirror.SameCalibration(factory_))'),
  ('TestFactoryCalibrationGuard', 'storage', 'beads/settings.cc',
    '  const bool loaded = status == STORAGE_OK || status == STORAGE_RESTORED;',
    '  const bool loaded = status == STORAGE_OK;'),
  ('TestCalibrationFromMirror', 'storage', 'beads/settings.cc',
    '    if (recovery_mode) {\n      state_ = defaults;\n    }\n',
    ''),
  ('TestCalibrationLost', 'storage', 'beads/settings.cc',
    '(&persistent_data_)) {\n      status = STORAGE_DAMAGED;',
    '(&persistent_data_)) {\n      status = STORAGE_OK;'),
  ('TestCalibrationLost', 'storage', 'beads/settings.cc',
    '    chunk_storage_.Lock();\n',
    ''),
  ('TestCalibrationLost', 'storage', 'beads/settings.cc',
    '    chunk_storage_.Lock();\n    state_ = defaults;',
    '    chunk_storage_.Lock();'),
  ('TestCalibrationFromMirror', 'storage', 'beads/settings.cc',
    '    if (!(fabsf(c.scale / f.scale - 1.0f) <= 0.25f) || \\',
    '    if (!(fabsf(c.scale / f.scale - 1.0f) <= 0.8f) || \\'),
  ('TestRepair', 'storage', 'beads/settings.cc',
    '      repair_ = chunk_storage_.Repair()\n',
    '      repair_ = !chunk_storage_.Repair()\n'),
  ('TestInterruptedRewrite', 'storage', 'beads/settings.cc',
    '  return status != STORAGE_NEW || recovery_mode;',
    '  return status == STORAGE_OK || recovery_mode;'),
  ('TestBlankSector', 'storage', 'beads/settings.cc',
    '  return status != STORAGE_NEW || recovery_mode;',
    '  return status != STORAGE_NEW;'),
  ('TestDamagedBuffer', 'backup', 'beads/background_buffer_backup.cc',
    '    if (Flash::Read(Sector<8>::start, &header, sizeof(header)) && \\',
    '    if ((memcpy(&header, (const void*)(Sector<8>::start), sizeof(header)),'
    ' true) && \\'),
  ('TestDamagedBuffer', 'backup', 'beads/background_buffer_backup.cc',
    '            Sector<8>::start + kFlashWordSize + uint32_t(i), block, size)) {\n'
    '      return false;',
    '            Sector<8>::start + kFlashWordSize + uint32_t(i), block, size)) {\n'
    '      return true;'),
  ('TestDamagedBuffer', 'backup', 'beads/background_buffer_backup.cc',
    '        readable = Flash::Read(address, words, kFlashWordSize);',
    '        Flash::Read(address, words, kFlashWordSize);'),
  ('TestDamagedBuffer', 'backup', 'beads/background_buffer_backup.cc',
    '          fill(&bytes[0], &bytes[kFlashWordSize], 0);',
    '          (void)bytes;'),
  ('TestStaleFlags', 'backup', 'beads/background_buffer_backup.cc',
    '    Flash::ClearErrors();\n'
    '    if (HAL_FLASHEx_Erase(&erase_params, &sector_error) == HAL_OK && \\',
    '    if (HAL_FLASHEx_Erase(&erase_params, &sector_error) == HAL_OK && \\'),
  ('TestStaleFlags', 'backup', 'beads/background_buffer_backup.cc',
    '    Flash::ClearErrors();\n    if (settings_->write_locked() || HAL_FLASH_Program(',
    '    if (settings_->write_locked() || HAL_FLASH_Program('),
  ('TestStaleFlags', 'backup', 'beads/background_buffer_backup.cc',
    '      Flash::ClearErrors();\n      if (settings_->write_locked() || HAL_FLASH_Program(',
    '      if (settings_->write_locked() || HAL_FLASH_Program('),
  ('TestLockedBackup', 'backup', 'beads/background_buffer_backup.cc',
    'int attempts) {\n  if (settings_->write_locked()) {',
    'int attempts) {\n  if (false) {'),
  ('TestLockedBackup', 'backup', 'beads/background_buffer_backup.cc',
    '    if (settings_->write_locked() || HAL_FLASH_Program(\n'
    '        FLASH_TYPEPROGRAM_FLASHWORD,\n'
    '        flash_address,',
    '    if (false || HAL_FLASH_Program(\n'
    '        FLASH_TYPEPROGRAM_FLASHWORD,\n'
    '        flash_address,'),
  ('TestEraseDamagedSectors', 'backup', 'beads/background_buffer_backup.cc',
    '    if (!Flash::IsReadable(Sector<8>::start + i * kSectorSize, kSectorSize)) {',
    '    if (true) {'),
  ('TestEraseDamagedSectors', 'backup', 'beads/background_buffer_backup.cc',
    '      EraseBufferSector(i, kFlashAttempts);',
    '      EraseBufferSector(i, 1);'),
  ('TestStuckBufferErase', 'backup', 'beads/background_buffer_backup.cc',
    ' HAL_OK && \\\n'
    '        Flash::IsBlank(Sector<8>::start + sector * kSectorSize, kSectorSize)) {',
    ' HAL_OK) {'),
  ('TestStuckBufferErase', 'backup', 'beads/background_buffer_backup.cc',
    '    erase_params.Sector = sector;',
    '    erase_params.Sector = sector + 8;'),
  ('TestStorageRepair', 'firmware', 'beads/beads.cc',
    '    background_buffer_backup.EraseDamagedSectors();',
    '    (void)0;'),
  ('TestStorageWarning', 'firmware', 'beads/beads.cc',
    '    ui.ShowStorageStatus();\n',
    ''),
  ('TestFaultCue', 'firmware', 'beads/beads.cc',
    '  boot_stage = BOOT_STAGE_RUNNING;\n', ''),
  ('TestUncalibratedCvs', 'firmware', 'beads/cv_reader.cc',
    '  if (!cv_.calibrated()) {\n    // A converter', '  if (false) {\n    // A converter'),
  ('TestFaultCue', 'firmware', 'beads/beads.cc',
    '  TIM1->CCR2 = 255;\n', '  TIM1->CCR2 = 0;\n'),
  ('TestFaultCue', 'firmware', 'beads/beads.cc',
    'TIM4->CCR3 = boot_stage > 1 ? on : 0;',
    'TIM4->CCR3 = boot_stage > 2 ? on : 0;'),
  ('TestFaultCue', 'firmware', 'beads/beads.cc',
    '  TIM3->CCR2 = 0;\n', ''),
  ('TestFaultCue', 'firmware', 'beads/beads.cc',
    '  boot_stage = BOOT_STAGE_SETTINGS;\n', ''),
  ('TestFaultCue', 'firmware', 'beads/beads.cc',
    '  boot_stage = BOOT_STAGE_FROZEN_BUFFER;\n  bool was_frozen', '  bool was_frozen'),
  ('TestFaultCue', 'firmware', 'beads/beads.cc',
    '    boot_stage = BOOT_STAGE_FROZEN_BUFFER;\n    background_buffer_backup',
    '    background_buffer_backup'),
  ('TestStorageWarning', 'firmware', 'beads/ui.cc',
    '      mode_ = MODE_STORAGE_WARNING;',
    '      mode_ = MODE_NORMAL;'),
  ('TestStorageWarning', 'firmware', 'beads/ui.cc',
    '  const bool accept_switch_events = !showing_storage_status();',
    '  const bool accept_switch_events = true;'),
  ('TestStorageWarning', 'firmware', 'beads/ui.cc',
    'const uint32_t kStorageStatusTime = 3000;',
    'const uint32_t kStorageStatusTime = 4000;'),
  ('TestStorageWarning', 'firmware', 'beads/ui.cc',
    '    case MODE_PANIC:\n    case MODE_STORAGE_WARNING:\n',
    '    case MODE_STORAGE_WARNING:\n      break;\n    case MODE_PANIC:\n'),
  ('TestStorageWarning', 'firmware', 'beads/ui.cc',
    '  if (mode_ != MODE_FACTORY_TEST && !showing_storage_status()) {',
    '  if (mode_ != MODE_FACTORY_TEST) {'),
  ('TestStorageRepair', 'firmware', 'beads/ui.cc',
    '          color.g = blink ? 255 : 0;',
    '          color.g = blink ? 255 : 255;'),
  ('TestStorageRepair', 'firmware', 'beads/ui.cc',
    '          color.g = blink ? 255 : 0;\n'
    '          for (int i = 0; i < MIX_PARAMETER_LAST; ++i) {\n'
    '            leds_.set(Led(LED_ASSIGN_1 + i), 255);',
    '          color.g = blink ? 255 : 0;\n'
    '          for (int i = 0; i < MIX_PARAMETER_LAST; ++i) {\n'
    '            leds_.set(Led(LED_ASSIGN_1 + i), 0);'),
  ('TestStorageRepair', 'firmware', 'beads/ui.cc',
    '          color.r = fast_blink ? 255 : 0;',
    '          color.r = 255;'),
  ('TestRepair', 'storage', 'beads/settings.cc',
    '    if (recovery_mode && status == STORAGE_OK) {',
    '    if (false) {'),
  # #53: codec restarts fade out first, FREEZE cancels the fade, and leaving
  # the synth keeps its stock reverb tail.
  ('TestCodecRestartFade', 'firmware', 'beads/beads.cc',
    '      if (!FadedOut()) {\n        return;\n      }\n      // elapsed',
    '      // elapsed'),
  ('TestCodecRestartFade', 'firmware', 'beads/beads.cc',
    '    codec_fade = false;\n    return;',
    '    return;'),
  # The firmware has no reverb clear: the mutation adds one, then calls it.
  ('TestSynthStopPreservesReverb', 'firmware',
    ('beads/dsp/processor.h', 'beads/beads.cc'),
    ('  void WasteCPUCycles(size_t size) {',
     '      processor.Configure(media, mono);\n'
     '      ConfigureAndStartCodec(false, mono_changed || synth_mode);'),
    ('  void ClearReverb() { reverb_.Clear(); }\n'
     '  void WasteCPUCycles(size_t size) {',
     '      processor.Configure(media, mono);\n'
     '      if (synth_mode) {\n'
     '        processor.ClearReverb();\n'
     '      }\n'
     '      ConfigureAndStartCodec(false, mono_changed || synth_mode);')),
  # #53: hold reset across clock changes and use Restart on rate changes.
  ('TestRestartOrder', 'codec', 'beads/drivers/codec.cc',
    '  if (!StartDma(block_size)) {\n    Stop();',
    '  CODEC_RESET_GPIO_PORT->BSRR = CODEC_RESET_GPIO_PIN;\n'
    '  if (!StartDma(block_size)) {\n    Stop();'),
  ('TestRestartOrder', 'codec', 'beads/drivers/codec.cc',
    '  HAL_Delay(kResetFrames * 1000 / previous_sample_rate + 2);',
    '  HAL_Delay(kResetFrames * 1000 / sample_rate + 2);'),
  ('TestRestartOrder', 'codec', 'beads/drivers/codec.cc',
    '  const int32_t kResetFrames = 2048;',
    '  const int32_t kResetFrames = 1024;'),
  ('TestOneFrameDelay', 'codec', 'beads/drivers/codec.cc',
    '    out[0] = out_buffer_[0];\n', ''),
  ('TestOneFrameDelay', 'codec', 'beads/drivers/codec.cc',
    '      out[i] = out_buffer_[i];', '      out[i] = out_buffer_[i + 1];'),
  ('TestOneFrameDelay', 'codec', 'beads/drivers/codec.cc',
    '    out_buffer_[0] = out_buffer_[block_size_];', ''),
  ('TestCodecKeepsClocks', 'firmware', 'beads/beads.cc',
    '      ? codec.Restart(codec_sample_rate, sr, sr / kBlockRate, callback)',
    '      ? (codec.Stop(), codec.Start(sr, sr / kBlockRate, callback))'),
  ('TestRejectedCalibrationCue', 'firmware', 'beads/ui.cc',
    '      if (mode_ == MODE_NORMAL && !calibrator_->Save()) {',
    '      if (mode_ == MODE_NORMAL && (calibrator_->Save(), false)) {'),
  ('TestRejectedCalibrationCue', 'firmware', 'beads/calibrator.h',
    '    std::copy(&c[0], &c[CV_ADC_CHANNEL_LAST], &calibration_data_[0]);\n',
    '    (void)c;\n'),
  ('TestRejectedCalibrationCue', 'firmware', 'beads/calibrator.h',
    '    std::copy(&data[0], &data[CV_ADC_CHANNEL_LAST], candidate.adc_calibration);\n',
    ''),
  ('TestUnfinishedCalibrationKept', 'firmware', 'beads/calibrator.h',
    '        calibration_data_[i].offset = -calibration_data_[i].scale * \\',
    '        settings_->mutable_persistent_data()->adc_calibration[i].offset = '
    '-calibration_data_[i].scale * \\'),
  ('TestUnfinishedCalibrationKept', 'firmware', 'beads/calibrator.h',
    '      calibration_data_[channel].scale = c->scale();',
    '      settings_->mutable_persistent_data()->adc_calibration[channel].scale '
    '= c->scale();'),
  # The calibrator checks first (#481); the settings' own refusal stays.
  ('TestOutOfRangeRecalibration', 'storage', 'beads/settings.cc',
    '    return false;\n  }\n  return chunk_storage_.SavePersistentData();',
    '    return true;\n  }\n  return chunk_storage_.SavePersistentData();'),
  ('TestRejectedCalibrationCue', 'firmware', 'beads/ui.cc',
    '        queue_.Touch();  // A full second of it after the save\'s erase.\n',
    ''),
  ('TestOutOfRangeRecalibration', 'storage', 'beads/settings.cc',
    '  if (!chunk_storage_.Usable(persistent_data_)) {',
    '  if (false) {'),
  ('TestOutOfRangeRecalibration', 'storage', 'beads/settings.cc',
    '  return ReadPreferredMirror(valid, data) ||',
    '  return (valid && ReadPreferredMirror(valid, data)) ||'),

  ('TestUnusableCalibrationWithoutMirror', 'storage', 'beads/settings.cc',
    '  } else if (lost || (loaded && !chunk_storage_.Usable(persistent_data_))) {',
    '  } else if (lost) {'),
  ('TestFactoryPrimaryInterruptedRecalibration', 'storage',
    'beads/settings_storage.h',
    '(!reference_ || !data.SameCalibration(*reference_) ||',
    '(true || !data.SameCalibration(*reference_) ||'),
  ('TestAppendAfterBlankGap', 'storage', 'beads/settings_storage.h',
    '!Flash::IsBlank(address + size, size)', 'false'),
  ('TestAppendBeforeUnreadableState', 'storage',
    ('beads/settings_storage.h', 'beads/settings_storage.h'),
    ('    // Compact if the slot after the gap is not safely blank.',
     '!Flash::IsBlank(address + size, size)'),
    ('    StateData stranded;',
     'ReadChunk(address + size, &stranded) == CHUNK_VALID')),
  ('TestRetryIncompleteErase', 'storage', 'beads/settings_storage.h',
    'if (Flash::IsBlank(address, FLASH_STORAGE_LAST - FLASH_STORAGE_BASE)) {',
    'if (true) {'),
  ('TestBackupLocksFlash', 'backup', 'beads/background_buffer_backup.cc',
    '~FlashLock() { HAL_FLASH_Lock(); }',
    '~FlashLock() { }'),
  ('TestCodecRestartRetry', 'firmware', 'beads/beads.cc',
    'codec_retry_sample_rate = started ? 0 : sr;',
    'codec_retry_sample_rate = 0;'),
  ('TestSynthFadeSurvivesTimerReset', 'firmware', 'beads/beads.cc',
    'if (synth_fade || (synth_mode_start_time &&',
    'if (false || (synth_mode_start_time &&'),
  ('TestRestartDmaFailure', 'codec', 'beads/drivers/codec.cc',
    '      HAL_DMA_Start(\n          &dma_sai_rx_,\n'
    '          (uint32_t)&sai_rx_.Instance->DR,\n'
    '          (uint32_t)(&rx_dma_buffer_[0]),\n'
    '          buffer_size_in_words) != HAL_OK)',
    '      (HAL_DMA_Start(\n          &dma_sai_rx_,\n'
    '          (uint32_t)&sai_rx_.Instance->DR,\n'
    '          (uint32_t)(&rx_dma_buffer_[0]),\n'
    '          buffer_size_in_words), false))'),
  ('TestRestartDmaAbortTimeout', 'codec', 'beads/drivers/codec.cc',
    '    if (!InitializeDMA() || !InitializeGPIODMA()) {',
    '    if (!InitializeGPIODMA()) {'),
  ('TestRestartDmaAbortTimeout', 'codec', 'beads/drivers/codec.cc',
    '    if (!InitializeDMA() || !InitializeGPIODMA()) {',
    '    if (!InitializeDMA()) {'),
  ('TestSuppressedStorageChord', 'firmware', 'beads/ui.h',
    '    return switches_.pressed(button) && !suppressed_press_[button];',
    '    return switches_.pressed(button);'),
  ('TestWarningChordDebounceBoundary', 'firmware', 'beads/ui.cc',
    '      suppressed_press_[i] = true;',
    '      suppressed_press_[i] = false;'),
  # #451: hours without a SEED edge keep the divider counters in range.
  ('TestLongGapCounters', 'trigger', 'beads/dsp/trigger_generator.cc',
    '  // Hours without an edge keep 4 x elapsed in range and still resynchronize.\n'
    '  elapsed_since_last_pulse_ = min(elapsed_since_last_pulse_, kMaxElapsed);\n',
    ''),
  ('TestLongGapCounters', 'trigger', 'beads/dsp/trigger_generator.cc',
    '      // Manual taps.\n'
    '      elapsed_since_last_pulse_ = min(elapsed_since_last_pulse_, kMaxElapsed);\n',
    '      // Manual taps.\n'),
  ('TestLongGapCounters', 'trigger', 'beads/dsp/trigger_generator.cc',
    ' ||\n          elapsed_since_last_pulse_ >= kMaxElapsed) {',
    ') {'),
  ('TestLongGapCounters', 'trigger', 'beads/dsp/trigger_generator.cc',
    'const int kMaxElapsed = (1 << 29) - 256;',
    'const int kMaxElapsed = 1 << 27;'),
  # #469: a stopped audio-rate SEED clock ends the free-running grains.
  ('TestStoppedAudioRateClock', 'trigger', 'beads/dsp/trigger_generator.cc',
    '    EndClockTracking();\n    density += linear_fm;',
    '    density += linear_fm;'),
  ('TestDelayModeEndsClockTracking', 'processor', 'beads/dsp/processor.cc',
    '    trigger_generator_.EndClockTracking();\n',
    ''),
  ('TestStoppedAudioRateClock', 'trigger', 'beads/dsp/trigger_generator.h',
    '      audio_rate_ = false;\n      accept_pulse_ = false;',
    '      audio_rate_ = false;'),
  ('TestStoppedAudioRateClock', 'trigger', 'beads/dsp/trigger_generator.cc',
    'elapsed_since_last_pulse_ >= 4 * audio_rate_interval_',
    'elapsed_since_last_pulse_ >= 400 * audio_rate_interval_'),
  # #475: gates delayed before SEED was unpatched are dropped.
  ('TestSeedReplugDiscardsDelayedGate', 'firmware', 'beads/beads.cc',
    '    event_delay.Reset();',
    '    (void)0;'),
  ('TestSeedReplugDiscardsDelayedGate', 'firmware',
    'beads/normalization_detector.cc',
    '    seed_became_normalized = !seed_was_normalized &&',
    '    seed_became_normalized = seed_was_normalized &&'),
  # #456: a same-rate pause lets the fade's queued blocks play out.
  ('TestRestartOrder', 'codec', 'beads/drivers/codec.cc',
    '  Pause();\n  memset(tx_dma_buffer_, 0, sizeof(tx_dma_buffer_));\n',
    '  Pause();\n'),
  ('TestPauseFinishesQueuedBlocks', 'codec', 'beads/drivers/codec.cc',
    '  callback_ = &Silence;\n#ifndef TEST',
    '  callback_ = &Silence;\n'
    '  memset(tx_dma_buffer_, 0, sizeof(tx_dma_buffer_));\n#ifndef TEST'),
  ('TestPauseFinishesQueuedBlocks', 'codec', 'beads/drivers/codec.cc',
    '  memset(out_buffer_, 0, sizeof(out_buffer_));\n  callback_ = &Silence;',
    '  callback_ = &Silence;'),
  # #533: a sector whose erase or rewrite fails isn't erased again until power-up,
  # unless the supply refused it; the other one keeps protecting the data.
  ('TestFailedRewriteWaitsForPowerUp', 'storage', 'beads/settings_storage.h',
    '    if (!supply_refused_ && !locked_) {',
    '    if (false) {'),
  ('TestFailedSettingsSectorErases', 'backup', 'beads/settings_storage.h',
    '    if (!supply_refused_ && !locked_) {',
    '    if (false) {'),
  ('TestSupplyRefusalStillRetries', 'storage', 'beads/settings_storage.h',
    '    if (!supply_refused_ && !locked_) {',
    '    if (!locked_) {'),
  ('TestSupplyRefusalStillRetries', 'storage', 'beads/settings_storage.h',
    '    supply_refused_ = supply_refused_ || Flash::SupplyLow();\n',
    ''),
  ('TestSupplyRefusalStillRetries', 'storage', 'beads/settings_storage.h',
    '    supply_refused_ = false;  // Only this rewrite\'s refusals count below.\n',
    ''),
  ('TestFailedMirrorSupplyRefusal', 'storage', 'beads/settings_storage.h',
    '    supply_refused_ = supply_refused_ || refused;\n',
    '    (void)refused;\n'),
  ('TestFailedMirrorSupplyRefusal', 'storage', 'beads/settings_storage.h',
    '        next_state_chunk_index_ = REWRITE_NEEDED;\n      }\n'
    '      uint32_t sector_error;',
    '      }\n      uint32_t sector_error;'),
  ('TestFailedMirrorRefusedErase', 'storage', 'beads/settings_storage.h',
    '    for (int attempt = 0; attempt < kFlashAttempts; ++attempt) {\n'
    '      if (Flash::SupplyLow()) {',
    '    for (int attempt = 0; attempt < kFlashAttempts; ++attempt) {\n'
    '      next_state_chunk_index_ = REWRITE_NEEDED;\n'
    '      if (Flash::SupplyLow()) {'),
  ('TestFailedRewriteWaitsForPowerUp', 'storage', 'beads/settings_storage.h',
    '    if (index == sector_index && sector_failed_) {',
    '    if (false) {'),
  ('TestFailedRewriteWaitsForPowerUp', 'storage', 'beads/settings_storage.h',
    '    if (sector_failed_ || mirror_failed_) {',
    '    if (sector_failed_) {'),
  ('TestFailedSectorKeepsMirror', 'storage', 'beads/settings_storage.h',
    '    if (sector_failed_ || mirror_failed_) {',
    '    if (mirror_failed_) {'),
  ('TestFailedMirrorKeepsSavingStates', 'storage', 'beads/settings_storage.h',
    '      (index == sector_index ? sector_failed_ : mirror_failed_) = true;',
    '      sector_failed_ = true;'),
  ('TestFailedRewriteWaitsForPowerUp', 'storage', 'beads/settings_storage.h',
    '    sector_failed_ = false;\n    mirror_failed_ = false;\n',
    '    sector_failed_ = true;\n    mirror_failed_ = true;\n'),
  ('TestFailedMirrorKeepsSavingStates', 'storage', 'beads/settings_storage.h',
    '    } else if (!mirror_failed_) {',
    '    } else if (true) {'),
  ('TestFailedMirrorAfterRestore', 'storage', 'beads/settings_storage.h',
    '    next_state_chunk_index_ = 1;\n',
    ''),
  ('TestRefusedCopyFailedSector', 'storage', 'beads/settings_storage.h',
    '        supply_refused_ = false;\n',
    ''),
  ('TestRefusedCopyFailedSector', 'storage', 'beads/settings_storage.h',
    '        refused = refused || supply_refused_;\n',
    ''),
  ('TestFailedMirrorAfterRefusal', 'storage', 'beads/settings_storage.h',
    '(!mirror_failed && next_state_chunk_index_ == REWRITE_NEEDED)',
    '(mirror_failed && next_state_chunk_index_ == REWRITE_NEEDED)'),
  ('TestFailedMirrorChosenOverFactory', 'storage', 'beads/settings_storage.h',
    '        (mirror_failed_ && !SectorCurrent()) ||\n',
    ''),
  ('TestFailedCopyStillRewrites', 'storage', 'beads/settings_storage.h',
    '      } else if (can_rewrite) {',
    '      } else {'),
  ('TestFailedSectorKeepsDrizzletMirror', 'storage', 'beads/settings_storage.h',
    '      } else if (can_rewrite) {', '      } else if (copied || !keep_state) {'),
  # #453: the mirror keeps a State copy through the sector's erase, retired
  # once the sector holds the State again.
  ('TestRolloverKeepsState', 'storage', 'beads/settings_storage.h',
    '        copied = CopyFits(slot) && WriteChunk(mirror_address(slot), state_data_);',
    '        copied = false;'),
  ('TestRolloverKeepsState', 'storage', 'beads/settings_storage.h',
    '          ReadMirrorState(state_data, &slot);',
    '          (void)slot;'),
  ('TestRolloverKeepsState', 'storage', 'beads/settings_storage.h',
    '      // No State survived the sector\'s rewrite: the mirror\'s copy did.\n'
    '      uint16_t slot;\n'
    '      ReadMirrorState(state_data, &slot);',
    '      (void)0;'),
  ('TestMirrorRecovery', 'storage', 'beads/settings_storage.h',
    '      } else if (status == CHUNK_INVALID && Retired(index)) {',
    '      } else {'),
  ('TestMirrorRecovery', 'storage', 'beads/settings_storage.h',
    '      if (words[i]) {\n        return false;',
    '      if (words[i] && false) {\n        return false;'),
  ('TestStaleMirrorCopy', 'storage', 'beads/settings_storage.h',
    '        if (!mirror_read_only) {\n          RetireMirrorState(false);',
    '        if (false) {\n          RetireMirrorState(false);'),
  ('TestStaleMirrorCopy', 'storage', 'beads/settings.cc',
    '        chunk_storage_.RetireMirrorState(unreadable);',
    '        (void)0;'),
  ('TestRetirementMatchesInRange', 'storage', 'beads/settings.cc',
    '        chunk_storage_.RetireMirrorState(unreadable);',
    '        chunk_storage_.RetireMirrorState(false);'),
  ('TestMirrorRecovery', 'storage', 'beads/settings_storage.h',
    '        mirror_address(slot + 1) <= MIRROR_LAST && \\\n',
    '        mirror_address(slot + 2) <= MIRROR_LAST && \\\n'),
  ('TestStaleMirrorCopy', 'storage', 'beads/settings_storage.h',
    '    return mirror_address(slot + 3) <= MIRROR_LAST;',
    '    return mirror_address(slot + 2) <= MIRROR_LAST;'),
  ('TestUnreadableTerminatorRewritten', 'storage', 'beads/settings_storage.h',
    '      const bool can_rewrite = copied || !keep_state || mirror_read_only;',
    '      const bool can_rewrite = copied || true || mirror_read_only;'),
  ('TestStaleMirrorCopy', 'storage', 'beads/settings_storage.h',
    '        (calibration != CHUNK_VALID || \\\n'
    '            mirror.SameCalibration(*persistent_data)) && '
    '\\\n        !DrizzletMirrorTrailer(mirror)) {',
    '        !DrizzletMirrorTrailer(mirror)) {'),
  ('TestInterruptedRewrite', 'storage', 'beads/settings_storage.h',
    '        copied = CopyFits(slot) && WriteChunk(mirror_address(slot), state_data_);',
    '        copied = CopyFits(slot) && WriteChunk(mirror_address(slot + 1), state_data_);'),
  # #532: checksummed foreign calibration trailers and mirror ownership.
  ('TestDrizzletMirror', 'storage', 'beads/settings_storage.h',
    '    if (valid && SameStoredCalibration(mirror, *persistent_data_)) {',
    '    if (valid && !memcmp(&mirror, persistent_data_, sizeof(PersistentData))) {'),
  ('TestDrizzletMirror', 'storage', 'beads/settings_storage.h',
    '    if (valid && SameStoredCalibration(mirror, *persistent_data_)) {\n'
    '      *mirror_read_only = ForeignMirror(&mirror);',
    '    if (valid && SameStoredCalibration(mirror, *persistent_data_)) {\n'
    '      *mirror_read_only = false;'),
  ('TestDrizzletMirror', 'storage', 'beads/settings_storage.h',
    'copied || !keep_state || mirror_read_only', 'copied || !keep_state'),
  ('TestDrizzletPadding', 'storage', 'beads/settings_storage.h',
    'a.SameCalibration(b) && KnownPadding(a) && KnownPadding(b)',
    'KnownPadding(a) && KnownPadding(b)'),
  ('TestDrizzletPadding', 'storage', 'beads/settings_storage.h',
    'a.SameCalibration(b) && KnownPadding(a) && KnownPadding(b)',
    'a.SameCalibration(b) && KnownPadding(b)'),
  ('TestDrizzletPadding', 'storage', 'beads/settings_storage.h',
    'a.SameCalibration(b) && KnownPadding(a) && KnownPadding(b)',
    'a.SameCalibration(b) && KnownPadding(a)'),
  ('TestDrizzletPadding', 'storage', 'beads/settings_storage.h',
    'marker != 0x5341 && marker != 0x424d', 'marker != 0x424d'),
  ('TestDrizzletUnmarkedMirror', 'storage', 'beads/settings_storage.h',
    'tag == 0x4c5a5244 || tag == 0x59504353', 'tag == 0x59504353'),
  ('TestDrizzletUnmarkedMirror', 'storage', 'beads/settings_storage.h',
    'tag == 0x4c5a5244 || tag == 0x59504353', 'tag == 0x4c5a5244'),
  ('TestDrizzletUnmarkedMirror', 'storage', 'beads/settings_storage.h',
    '        !DrizzletMirrorTrailer(mirror)) {', '        true) {'),
  ('TestDrizzletPadding', 'storage', 'beads/settings_storage.h',
    '      if (padding[i] != 0xff) {', '      if (false) {'),
  ('TestDrizzletUnmarkedMirror', 'storage', 'beads/settings_storage.h',
    '        if (!DrizzletMirrorTrailer(*persistent_data)) {', '        if (true) {'),
  ('TestDrizzletUnmarkedMirror', 'storage', 'beads/settings_storage.h',
    '(!deferred || CopyFits(slot)) && !ForeignMirror()',
    '(!deferred || CopyFits(slot))'),
  ('TestTuneupRebuildsMarkedMirror', 'storage', 'beads/settings_storage.h',
    '    if (DrizzletMirrorTrailer(mirror)) {', '    if (false) {'),
  ('TestTuneupRebuildsMarkedMirror', 'storage', 'beads/settings_storage.h',
    '    if (mirror && DrizzletMirrorTrailer(*mirror)) {',
    '    if (mirror && DrizzletTrailer(*mirror)) {'),
  ('TestStockBootAfterTuneupErase', 'storage', 'beads/settings_storage.h',
    '      if (!reset_calibration && reference_ &&',
    '      if (false && !reset_calibration && reference_ &&'),
  ('TestStockBootAfterTuneupErase', 'storage', 'beads/settings_storage.h',
    '      if (!reset_calibration && reference_ &&',
    '      if (reference_ &&'),
  ('TestTuneupCopyAfterOptions', 'storage', 'beads/settings_storage.h',
    '        if (!DrizzletMirrorTrailer(*persistent_data)) {',
    '        if (!ForeignMirror(persistent_data)) {'),
  ('TestTuneupCopyAfterOptions', 'storage', 'beads/settings_storage.h',
    '        !DrizzletMirrorTrailer(mirror)) {',
    '        !ForeignMirror(&mirror)) {'),
  ('TestFailedMirrorKeepsStateAcrossErase', 'storage', 'beads/settings_storage.h',
    '    if (valid && SameStoredCalibration(mirror, *persistent_data_)) {\n'
    '      *mirror_read_only = ForeignMirror(&mirror);',
    '    if (valid && SameStoredCalibration(mirror, *persistent_data_)) {\n'
    '      *mirror_read_only = mirror_failed_ || ForeignMirror(&mirror);'),
  ('TestFactoryPrimaryCopiesState', 'storage', 'beads/settings_storage.h',
    'persistent_data_->SameCalibration(*reference_) && !Usable(mirror)) {\n'
    '        *mirror_read_only = ForeignMirror(&mirror);',
    'persistent_data_->SameCalibration(*reference_) && !Usable(mirror)) {\n'
    '        *mirror_read_only = true;'),
  ('TestFactoryPrimaryPowerCuts', 'storage', 'beads/settings_storage.h',
    'persistent_data_->SameCalibration(*reference_) && !Usable(mirror)) {\n'
    '        *mirror_read_only = ForeignMirror(&mirror);',
    'persistent_data_->SameCalibration(*reference_) && !Usable(mirror)) {\n'
    '        *mirror_read_only = false;'),
  # #482: States ending at an unreadable word are rewritten at power-up only.
  ('TestUnreadableTerminatorRewritten', 'storage', 'beads/settings.cc',
    '      if (rewrite && unreadable) {',
    '      if (false) {'),
  ('TestUnreadableTerminatorRewritten', 'storage', 'beads/settings_storage.h',
    '        ReadChunk(chunk_address(index), &state) == CHUNK_UNREADABLE;',
    '        ReadChunk(chunk_address(index), &state) != CHUNK_VALID;'),
  ('TestCalibrationExitResumesNormalization', 'firmware', 'beads/ui.cc',
    '      calibrator_->ResumeNormalization();',
    '      (void)0;'),
  ('TestSynthEntryCancelsBackup', 'firmware', 'beads/beads.cc',
    '        if (background_buffer_backup.saving()) {',
    '        if (false) {'),
  ('TestSynthEntryCancelsBackupRetry', 'firmware', 'beads/beads.cc',
    '        if (background_buffer_backup.saving()) {',
    '        if (background_buffer_backup.busy()) {'),
  ('TestBackupRetryLed', 'firmware', 'beads/ui.cc',
    'background_buffer_backup_->saving()',
    'background_buffer_backup_->busy()'),
  ('TestBackupRetryLed', 'firmware', 'beads/ui.cc',
    'const bool saving = state.disable_autosave',
    'const bool saving = false'),
  ('TestBackupRetryLed', 'firmware',
    ('beads/background_buffer_backup.cc', 'beads/background_buffer_backup.cc'),
    ('  retry_pending_ = true;  // Keep the save indicator active during the write.',
     '      if (commit_pending_) {\n        CommitSave();'),
    ('',
     '      if (commit_pending_) {\n        retry_pending_ = false;\n        CommitSave();')),
  # #481: a refused calibration never reaches the CVs.
  ('TestRejectedCalibrationCue', 'firmware', 'beads/calibrator.h',
    '    if (!settings_->CalibrationPlausible(candidate)) {',
    '    Publish(candidate);\n    if (!settings_->CalibrationPlausible(candidate)) {'),
  ('TestRejectedCalibrationCue', 'firmware', 'beads/calibrator.h',
    '    if (!settings_->CalibrationPlausible(candidate)) {',
    '    if (false) {'),
  # #464: the factory test's save runs in the main loop, after its reply
  # is held; the accepted run is saved, not the calibrator's latest.
  ('TestFactoryCalibrationRepeat', 'firmware', 'beads/factory_test.cc',
    '          save_pending_ = true;\n',
    '          calibrator_->Save(accepted_);\n'),
  ('TestFactoryCalibrationRestart', 'firmware', 'beads/factory_test.h',
    '        if (!save_pending_) {\n          debug_port_.Write(response);\n        }',
    '        debug_port_.Write(response);'),
  ('TestFactoryCalibrationRestart', 'firmware', 'beads/factory_test.h',
    '    if (running() && !save_pending_) {',
    '    if (running()) {'),
  ('TestFactoryCalibrationRestart', 'firmware', 'beads/factory_test.cc',
    '    debug_port_.Write(calibrator_->Save(accepted_));',
    '    debug_port_.Write(calibrator_->Save());'),
  ('TestFactoryCalibrationRestart', 'firmware', 'beads/factory_test.cc',
    '    debug_port_.Write(calibrator_->Save(accepted_));',
    '    calibrator_->Save(accepted_);\n    debug_port_.Write(1);'),
  ('TestMainLoopMatchesHarness', 'firmware', 'beads/beads.cc',
    '    ui.DoEvents();\n    factory_test.DoEvents();\n',
    '    ui.DoEvents();\n'),
  # #432, #467: FREEZE since the last block holds a handoff, not the first
  # codec start.
  ('TestFreezeAtHandoff', 'firmware', 'beads/beads.cc',
    '      (ui.freeze_button_state() || freeze_input.Read())) {',
    '      (freeze_input.Read())) {'),
  ('TestFreezeAtHandoff', 'firmware', 'beads/beads.cc',
    '      (ui.freeze_button_state() || freeze_input.Read())) {',
    '      (ui.freeze_button_state())) {'),
  # A FREEZE seen only live holds the handoff, not the synth entry timer.
  ('TestLiveFreezeKeepsSynthTimer', 'firmware', 'beads/beads.cc',
    '    codec_fade = false;\n    synth_fade = false;\n    return;',
    '    codec_fade = false;\n    synth_fade = false;\n    synth_mode_start_time = 0;\n    return;'),
  ('TestFreezeAtBoot', 'firmware', 'beads/beads.cc',
    '  if (codec_sample_rate &&\n      (ui.freeze_button_state()',
    '  if (true &&\n      (ui.freeze_button_state()'),
  # #483: a thaw refused for a low supply is saved once it recovers, once.
  ('TestLowSupplyThaw', 'backup', 'beads/background_buffer_backup.cc',
    '  thaw_pending_ = !SaveState(false) && settings_->supply_refused();',
    '  SaveState(false);\n  thaw_pending_ = false;'),
  # Inferring the refusal from the supply before and after the save.
  ('TestLowSupplyThaw', 'backup', 'beads/background_buffer_backup.cc',
    '  thaw_pending_ = !SaveState(false) && settings_->supply_refused();',
    '  const bool low = Flash::SupplyLow();\n'
    '  thaw_pending_ = !SaveState(false) && (low || Flash::SupplyLow());'),
  ('TestLowSupplyThaw', 'backup', 'beads/settings_storage.h',
    '        supply_refused_ = true;\n        return false;\n      }\n      ClearErrors();\n      if (HAL_FLASH_Program(',
    '        return false;\n      }\n      ClearErrors();\n      if (HAL_FLASH_Program('),
  ('TestLowSupplyThaw', 'backup', 'beads/settings_storage.h',
    '        supply_refused_ = true;\n        return false;\n      }\n      ClearErrors();\n      FLASH_EraseInitTypeDef',
    '        return false;\n      }\n      ClearErrors();\n      FLASH_EraseInitTypeDef'),
  ('TestLowSupplyThaw', 'backup', 'beads/background_buffer_backup.cc',
    '  if (thaw_pending_ && !Flash::SupplyLow() &&',
    '  if (false &&'),
  ('TestLowSupplyThaw', 'backup', 'beads/background_buffer_backup.cc',
    '      thaw_retries_ < kMaxBackupRetries &&',
    '      thaw_retries_ <= kMaxBackupRetries &&'),
  ('TestLowSupplyThaw', 'backup', 'beads/background_buffer_backup.cc',
    '          (kBackupDelay << thaw_retries_)) {',
    '          0) {'),
  ('TestLowSupplyThaw', 'backup', 'beads/background_buffer_backup.cc',
    '          (kBackupDelay << thaw_retries_)) {',
    '          kBackupDelay) {'),
  ('TestLowSupplyThaw', 'backup', 'beads/background_buffer_backup.cc',
    '  if (!freeze_state && !previous_freeze_state_) {\n    RetryThaw();',
    '  if (!previous_freeze_state_) {\n    RetryThaw();'),
  ('TestLowSupplyThaw', 'backup', 'beads/background_buffer_backup.cc',
    '  if (!freeze_state && !previous_freeze_state_) {\n    RetryThaw();',
    '  if (!freeze_state) {\n    RetryThaw();'),
  ('TestMainLoopMatchesHarness', 'firmware', 'beads/beads.cc',
    '    } else if (!ui.freeze_led_state()) {\n      background_buffer_backup.RetryThaw();\n    }',
    '    }'),
  ('TestMainLoopMatchesHarness', 'firmware', 'beads/beads.cc',
    '    } else if (!ui.freeze_led_state()) {\n      background_buffer_backup.RetryThaw();',
    '    } else {\n      background_buffer_backup.RetryThaw();'),
  ('TestLowSupplyThaw', 'backup', 'beads/background_buffer_backup.cc',
    '      thaw_retries_ = 0;\n      SaveThaw();\n    }',
    '      thaw_retries_ = 0;\n      SaveState(false);\n    }'),
  # #237: 2021/2024 grain stealing rotates below 5 ms and sorts from 5 ms.
  ('TestGrainStealing', 'granular', 'beads/dsp/granular_player.h',
    'if (grain_interval_ < instant_crossfade_time_) {',
    'if (grain_interval_ <= instant_crossfade_time_) {'),
  ('TestGrainStealing', 'granular', 'beads/dsp/granular_player.h',
    'if (grain_interval_ < instant_crossfade_time_) {',
    'if (grain_interval_ < 5 * instant_crossfade_time_) {'),
  ('TestGrainStealing', 'granular', 'beads/dsp/granular_player.h',
    'fade_time[0] = grain_interval_ + 1;',
    'fade_time[0] = grain_interval_;'),
  # #504: hours without a grain never overflow the grain interval.
  ('TestGrainIntervalLimit', 'firmware', 'beads/beads.cc',
    '    processor.LimitGrainInterval();\n',
    ''),
  ('TestGrainIntervalLimit', 'firmware', 'beads/beads.cc',
    '    synth.LimitGrainInterval();\n',
    ''),
  ('TestGrainIntervalLimit', 'firmware', 'beads/dsp/processor.h',
    '    processor_clean_tape_.LimitGrainInterval();\n',
    ''),
  ('TestLongGrainPause', 'granular', 'beads/dsp/granular_player.h',
    'const int kMaxGrainInterval = 1 << 30;',
    'const int kMaxGrainInterval = 1 << 12;'),
  ('TestLongGrainPause', 'granular', 'beads/dsp/processor.h',
    '    processor_digital_.LimitGrainInterval();\n',
    ''),
  ('TestSynthLongGrainPause', 'wavetable', 'beads/dsp/synth.h',
    '    wavetable_granular_player_.LimitInterval();\n',
    ''),
  ('TestKnobCalibrationBounded', 'pots_adc', 'beads/drivers/pots_adc.cc',
    'const int kCalibrationAttempts = 3;',
    'const int kCalibrationAttempts = 4;'),
  ('TestKnobCalibrationBounded', 'pots_adc', 'beads/drivers/pots_adc.cc',
    '  for (int i = 0; i < kCalibrationAttempts; ++i) {',
    '  for (int i = 0; i <= kCalibrationAttempts; ++i) {'),
  ('TestKnobCalibrationBounded', 'pots_adc', 'beads/drivers/pots_adc.cc',
    '  adc->Lock = HAL_LOCKED;\n',
    ''),
  ('TestKnobCalibrationBounded', 'pots_adc', 'beads/drivers/pots_adc.cc',
    '        32768);',
    '        16384);'),
  ('TestKnobCalibrationBounded', 'pots_adc', 'beads/drivers/pots_adc.cc',
    'fill(&values_[0], &values_[POTS_ADC_CHANNEL_FIRST_DIRECT_CHANNEL], 32768);',
    'fill(&values_[0], &values_[POTS_ADC_CHANNEL_FIRST_DIRECT_CHANNEL], 0);'),
  ('TestLongSliceEndsAtZero', 'delay', 'beads/dsp/delay_controller.h',
    '    phase_ = 1.0f - float(remaining_) * phase_increment_;',
    '    phase_ = std::min(phase_ + phase_increment_, 1.0f);'),
  ('TestLongSliceEnvelope', 'delay', 'beads/dsp/delay_controller.h',
    '    phase_ = 1.0f - float(remaining_) * phase_increment_;',
    '    phase_ += phase_increment_;'),
  ('TestFormat', 'backup', 'beads/background_buffer_backup.cc',
    '        processor_->RebuildDelayTail();\n',
    ''),
  ('TestFormat', 'backup', 'beads/background_buffer_backup.cc',
    '      copy(&overhang[0], &overhang[sizeof(header.overhang)],',
    '      copy(&overhang[0], &overhang[0],'),
  ('TestStock', 'backup', 'beads/background_buffer_backup.cc',
    '        if (header.crc_tag == kCrcTag) {',
    '        if (true) {'),
  ('TestRestoredBufferEnd', 'firmware', 'beads/dsp/delay_line.h',
    '      *mutable_item(max_delay / ItemType::bundle_size + i) = item(i);',
    '      *mutable_item(max_delay / ItemType::bundle_size + i) = item(i + 1);'),
  # #586: a hold during catch-up keeps the value being played.
  # #605: a knob stays with the button that holds it.
  ('TestKnobOwner', 'firmware', 'beads/ui.cc',
    'if (!assignable_cv_pot_[i].held()) {', 'if (true) {'),
  ('TestKnobOwner', 'firmware', 'beads/ui.cc',
    '      knob_button_[i] = SWITCH_LAST;\n', ''),
  ('TestKnobOwner', 'firmware', 'beads/ui.cc',
    '!ignore_release_[other] && !switches_.up(other);',
    'other == SWITCH_LAST;'),
  ('TestKnobOwner', 'firmware', 'beads/ui.cc',
    '  if (knob_button_[i] == SWITCH_LAST) {\n    assignable',
    '  if (false) {\n    assignable'),
  ('TestKnobOwner', 'firmware', 'beads/pot_controller.h',
    '    previous_value_ = value_;  // The 3% is measured from this press.\n',
    ''),
  ('TestKnobOwner', 'firmware', 'beads/ui.cc',
    'knob_button_[MIX_PARAMETER_FEEDBACK] == SWITCH_MEDIA && \\\n', '\\\n'),
  ('TestKnobOwner', 'firmware', 'beads/ui.cc',
    'if (!(knob_button_[0] == SWITCH_MEDIA &&\n',
    'if (!(true &&\n'),
  ('TestLockDuringCatchUp', 'pot', 'beads/pot_controller.h',
    'if (!was_catching_up_) {',
    'if (true) {'),
  # Unlocking a knob that is not held changes nothing.
  ('TestUnlockUnheld', 'pot', 'beads/pot_controller.h',
    '} else if (state_ == POT_STATE_LOCKING) {', '} else {'),


]
GUARD = 'const int16_t wav_integrated_waves[] = {'
# A case with several edits gives tuples of equal length.
def listed(value):
  return value if isinstance(value, tuple) else (value,)
cases = [(n, s, listed(f), listed(b), listed(a)) for n, s, f, b, a in cases]
# Validate every replacement before creating a disposable source tree.
for name, suite, sources, befores, afters in cases:
  assert len(sources) == len(befores) == len(afters), name
  for source, before in zip(sources, befores):
    pattern = before if before is not None else GUARD
    assert (root / source).read_text().count(pattern) == 1, (name, pattern)


def shard_indices(count, shard, shards):
  # Shard K of N runs every case whose 1-based index is K modulo N, so the
  # N shards together run each case exactly once.
  return [i for i in range(1, count + 1) if (i - 1) % shards == shard - 1]


for shards in range(1, 17):
  indices = sorted(i for shard in range(1, shards + 1)
      for i in shard_indices(len(cases), shard, shards))
  assert indices == list(range(1, len(cases) + 1)), shards
if '--patterns-only' in sys.argv:
  print('All %d mutation patterns occur exactly once' % len(cases))
  raise SystemExit(0)

if '--merge' in sys.argv:
  # Joins shard reports into one, as a serial run writes it; every case must
  # appear exactly once.
  arguments = sys.argv[sys.argv.index('--merge') + 1:]
  out = pathlib.Path(arguments[0]).resolve()
  out.mkdir(parents=True, exist_ok=True)
  merged = {}
  for directory in map(pathlib.Path, arguments[1:]):
    for index, result in json.loads((directory / 'results.json').read_text()):
      assert index not in merged, index
      merged[index] = result
    for log in directory.glob('*.log'):
      shutil.copy(log, out / log.name)
  missing = sorted(set(range(1, len(cases) + 1)) - set(merged))
  assert not missing, 'cases not run: %s' % missing
  assert set(merged) == set(range(1, len(cases) + 1)), 'unexpected case indices'
  results = [merged[index] for index in sorted(merged)]
  (out / 'mutations.txt').write_text('\n'.join(results) + '\n')
  print('Merged %d mutation results' % len(results))
  raise SystemExit(0)

assert not ('--only' in sys.argv and '--shard' in sys.argv), \
    '--only and --shard select cases differently; use one'
if '--only' in sys.argv:
  selected = sys.argv[sys.argv.index('--only') + 1]
  cases = [case for case in cases if case[0] == selected]
  assert cases, selected
  del sys.argv[sys.argv.index('--only'):sys.argv.index('--only') + 2]

selected_indices = set(range(1, len(cases) + 1))
if '--shard' in sys.argv:
  shard, shards = map(int,
      sys.argv[sys.argv.index('--shard') + 1].split('/'))
  assert 1 <= shard <= shards, (shard, shards)
  selected_indices = set(shard_indices(len(cases), shard, shards))
  del sys.argv[sys.argv.index('--shard'):sys.argv.index('--shard') + 2]

out = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else
    'beads/test/.runs/mutations').resolve()
out.mkdir(parents=True, exist_ok=True)
jobs = '-j4'
started = time.monotonic()
results = []
indexed = []
survivors = []
with tempfile.TemporaryDirectory(prefix='.mutation-', dir='beads/test') as tmp:
  work = pathlib.Path(tmp).resolve()
  for directory in ('beads', 'stmlib'):
    shutil.copytree(root / directory, work / directory,
        ignore=shutil.ignore_patterns('.runs', '.mutation-*',
            '__pycache__', 'core*', 'build'))
  for index, (name, suite, sources, befores, afters) in enumerate(cases, 1):
    if index not in selected_indices:
      continue
    paths = [work / source for source in sources]
    originals = [path.read_text() for path in paths]
    source = sources[0]
    line = 0
    change = []
    for path, before, after in zip(paths, befores, afters):
      original = path.read_text()
      if before is not None:
        mutated = original.replace(before, after)
        change.append(before + ' -> ' + after)
      else:
        # Drop the duplicated final row to expose the overread.
        start = original.index(GUARD)
        end = original.index('};', start)
        values = list(re.finditer(r'-?\d+', original[start:end]))
        cut = start + values[-260].start()
        mutated = original[:cut] + original[end:]
        change.append('remove the final 260-sample guard row')
      if not line:
        line = original.count('\n', 0, original.index(
            before if before is not None else GUARD)) + 1
      path.write_text(mutated)
    change = ' AND '.join(change)
    test = work / ('beads/test/' + suite + '_test.cc')
    original_test = test.read_text()
    log = out / ('%02d-%s.log' % (index, name))
    try:
      if suite != 'wavetable':
        # Run only the named test: it must fail by itself.
        main = original_test.index('\nint main(')
        first = re.compile(r'\n  Test\w+\(\);').search(
            original_test, main).group(0)[1:]
        cut = original_test.index(first, main)
        test.write_text(original_test[:cut] + name + '();\n' +
            '  return test_checker.failures() ? 1 : 0;\n}\n')
      command = ['nice', '-n', '10', 'make', '-s', jobs, '-f',
          'beads/test/' + suite + '.mk', 'test']
      with log.open('w') as stream:
        run = subprocess.run(command, cwd=work, stdout=stream,
            stderr=subprocess.STDOUT, timeout=600)
      failure = log.read_text()
      # A mutation that does not compile proves nothing.
      assert not re.search(r'^\S+:\d+:\d+: (fatal )?error:', failure,
          re.MULTILINE), failure
      if run.returncode == 0:
        survivors.append(f'{name}: {source}:{line}: {change}')
        print('SURVIVED ' + survivors[-1], flush=True)
        continue
      # The named test fails, or a sanitizer trips inside it.
      assert re.search('ERROR: ' + name + ':|runtime error: |ERROR: '
          'AddressSanitizer:', failure), failure
      evidence = next(x for x in failure.splitlines()
          if re.search('ERROR: |runtime error: ', x))
      results.append(f'{name}: {source}:{line}: {change}\n  {evidence}')
      indexed.append((index, results[-1]))
      print(results[-1], flush=True)
    finally:
      for path, original in zip(paths, originals):
        path.write_text(original)
      test.write_text(original_test)
(out / 'mutations.txt').write_text('\n'.join(results) + '\n')
(out / 'results.json').write_text(json.dumps(indexed) + '\n')
print('Mutation runtime: %.2f s' % (time.monotonic() - started))
if survivors:
  print('%d mutations survived their tests' % len(survivors), file=sys.stderr)
  raise SystemExit(1)
