// Copyright 2017-2021 Emilie Gillet.
//
// Author: Emilie Gillet (emilie.o.gillet@gmail.com)
// Author: Frédéric Meslin (fred@fredslab.net)
// Author: Oliver Rockstedt (info@sourcebox.de)
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
// 
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
// 
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.
// 
// See http://creativecommons.org/licenses/MIT/ for more information.

#include <algorithm>

#include "beads/background_buffer_backup.h"
#include "beads/calibrator.h"
#include "beads/cv_reader.h"
#include "beads/drivers/codec.h"
#include "beads/drivers/debug_pin.h"
#include "beads/drivers/flash.h"
#include "beads/drivers/freeze_input.h"
#include "beads/drivers/seed_input.h"
#include "beads/drivers/system.h"
#include "beads/drivers/watchdog.h"
#include "beads/dsp/fx/abyss.h"
#include "beads/dsp/resonestor.h"
#include "beads/dsp/fx/oliverb.h"
#include "beads/dsp/plaits_synth.h"
#include "beads/dsp/rings_synth.h"
#ifdef PLAITS_BLOBS
#include "beads/blob/region_loader.h"
#include "stmlib/utils/random.h"
#endif  // PLAITS_BLOBS
#include "beads/dsp/processor.h"
#include "beads/dsp/synth.h"
#include "beads/blob/synth_choice.h"
#include "beads/dwt_calibration.h"
#include "beads/dsp/grain_voice.h"
#include "beads/engine_transition.h"
#include "beads/factory_test.h"
#include "beads/gain_control.h"
#include "beads/normalization_detector.h"
#include "beads/settings.h"
#include "beads/ui.h"

using namespace std;
using namespace beads;
using namespace stmlib;

#ifdef BEADS_EXTENDED_AUDIO
extern Abyss abyss;
extern beads::RandomWalkModulation abyss_modulation[4];
extern beads::Limiter abyss_limiter;
extern Resonestor resonestor;
extern CvReader cv_reader;
extern GainControl gain_control;
extern NormalizationDetector normalization_detector;
extern Oliverb oliverb;
extern beads::Limiter oliverb_limiter;
extern Processor::Media oliverb_media;
extern Processor processor;
extern Settings settings;
extern Synth synth;
extern PlaitsSynth plaits_synth;
extern RingsSynth rings_synth;
extern Ui ui;
extern EngineTransition transition;
extern int synth_mode_start_time;
extern bool synth_mode;
extern GrainVoice grain_voice;
#ifdef TEST
extern void (*test_voice_rendered)();
#endif  // TEST
#ifdef BEADS_GRAIN_AUDIO
extern bool fixed_reverb_decay;
#endif  // BEADS_GRAIN_AUDIO
extern uint8_t seed_latch_mode;
extern bool seed_latch_enabled;
extern GateFlags previous_seed;
extern stmlib::DelayLine<Codec::Event, 256> event_delay;
extern uint8_t active_processor_mode;
#ifdef DWT_CALIBRATION
extern uint8_t delay_buffer_1[512 * 1024];
extern uint8_t delay_buffer_2[256 * 1024];
extern uint16_t reverb_buffer[32768];
#endif  // DWT_CALIBRATION
#else
const bool skip_factory_test = false;
const float kReverbLimiterRelease = 6.0f;
const float kReverbLimiterThreshold = 0.9f;

uint8_t delay_buffer_1[512 * 1024]
    __attribute__ ((section (".ramd1"), aligned (4)));
uint8_t delay_buffer_2[256 * 1024]
    __attribute__ ((section (".ramd2"), aligned (4)));
uint16_t reverb_buffer[32768] __attribute__ ((section (".ramd3")));

// Plaits borrows bank 0; Configure clears it before other users return.
// Exclude its last byte: 12-bit media never clear it.
// STATIC_ASSERT names its type by line, so this stays off the lines
// that plaits_region.h uses (107-109).
STATIC_ASSERT(kPlaitsSynthRamSize < 256 * 1024, plaits_voices_in_bank_0);
const size_t kBank0Size = 256 * 1024 - 1;

BackgroundBufferBackup background_buffer_backup;
Calibrator calibrator;
CvReader cv_reader;
Codec codec;
FactoryTest factory_test;
FreezeInput freeze_input;
GainControl gain_control;
NormalizationDetector normalization_detector;
PlaitsSynth plaits_synth;
RingsSynth rings_synth;
#ifdef PLAITS_BLOBS
// Read once at boot; its identity record is readable over SWD.
PlaitsRegion plaits_region;
#endif  // PLAITS_BLOBS
// What can play, what plays, and which synth's RAM is in bank 0.
uint8_t playable_synths;
EngineTransition transition;
Abyss abyss;
// TIME, SIZE, SHAPE and PITCH: smooth movement, as the Plaits drone.
RandomWalkModulation abyss_modulation[4];
beads::Limiter abyss_limiter;
Resonestor resonestor;
Processor processor;
Oliverb oliverb;
beads::Limiter oliverb_limiter;
bool oliverb_mode;
bool oliverb_restore_pending;
Processor::Media oliverb_media;
uint8_t active_processor_mode;
SeedInput seed_input;
Settings settings;
// One Plaits voice recorded by the grains in place of the six, when the
// profile asks; its RAM stays in DTCM, and the tape keeps all its memory.
GrainVoice grain_voice;
uint8_t grain_voice_ram[kPlaitsVoiceRamSize] __attribute__ ((aligned (8)));
bool grain_voice_available;
bool grain_voice_playing;
#ifdef TEST
// Called where SysTick may change the options, between the voice and grains.
void (*test_voice_rendered)();
#endif  // TEST
Synth synth;
Ui ui;

volatile bool ready = false;
uint8_t resonator_placement;

// The page's curated value, or the exact one Hygrostat fixed.
float ResonatorValue(ProfileFeature feature, float curated, float scale) {
  const ProfileEntry& e = settings.profile().entry(feature);
  return e.state == PROFILE_FIXED ? float(e.value) * scale : curated;
}

// Oliverb and the dedicated processors replace the resonator's engine.
void SetResonatorAvailable() {
  ui.set_resonator_available(active_processor_mode != PROCESSOR_OLIVERB &&
      !DedicatedProcessor(active_processor_mode) &&
      processor.resonator_available());
}

void UpdateResonator() {
  if (!ui.resonator()) {
    return;
  }
  const ResonatorMaterial& material = kResonatorMaterials[
      ui.resonator_material()];
  ResonatorControls c;
  c.structure = ResonatorValue(
      FEATURE_RESONATOR_STRUCTURE, material.structure, 1.0f / 256.0f);
  c.brightness = ResonatorValue(
      FEATURE_RESONATOR_BRIGHTNESS, material.brightness, 1.0f / 256.0f);
  c.damping = ResonatorValue(FEATURE_RESONATOR_DAMPING,
      kResonatorRingTimes[ui.resonator_ring()], 1.0f / 256.0f);
  // The CV also reaches FEEDBACK (destination 0): the resonator holds the knob.
  c.feedback = ui.mix_parameter(Ui::MIX_PARAMETER_FEEDBACK) * 1.005f;
  CONSTRAIN(c.feedback, 0.0f, 1.0f);
  c.hold_feedback = ui.resonator_assigned();
  if (ui.resonator_assigned()) {
    c.damping += cv_reader.cv(CV_ADC_CHANNEL_ASSIGN) - 0.002f;
    // Below the table's last entry, as Rings holds STRUCTURE.
    CONSTRAIN(c.damping, 0.0f, 0.9995f);
  }
  c.position = ResonatorValue(
      FEATURE_RESONATOR_POSITION, kResonatorPosition, 1.0f / 256.0f);
  c.amount = ResonatorValue(FEATURE_RESONATOR_AMOUNT, 1.0f, 1.0f / 128.0f);
  // An exact structure is Rings' curve, even under a Drizzlet object.
  c.modes = settings.profile().entry(FEATURE_RESONATOR_STRUCTURE).state ==
      PROFILE_FIXED ? NULL : material.modes;
  c.chord_gain = material.chord_gain;
  processor.set_resonator_controls(c);
}

// #define PROFILE_INTERRUPT

// How far the start-up got, shown by the fault cue: one ASSIGN LED per stage.
enum BootStage {
  BOOT_STAGE_HARDWARE,
  BOOT_STAGE_SETTINGS,
  BOOT_STAGE_SOUNDS,
  BOOT_STAGE_RUNNING
};

volatile uint8_t boot_stage = BOOT_STAGE_HARDWARE;

// Drive the fault LEDs directly in case the LED driver code is damaged.
// Once started, the watchdog restarts the module and clears the cue.
void ShowFault() {
  const uint32_t on = 191;
  TIM1->CCR1 = 0;  // The RGB LED sinks current.
  TIM1->CCR2 = 255;
  TIM1->CCR3 = 255;
  TIM3->CCR1 = 0;
  TIM3->CCR2 = 0;
  TIM3->CCR3 = 0;
  TIM4->CCR2 = boot_stage > 0 ? on : 0;
  TIM4->CCR3 = boot_stage > 1 ? on : 0;
  TIM4->CCR4 = boot_stage > 2 ? on : 0;
}

extern "C" {

void SysTick_Handler() {
  // Takes about 2µs to complete
  HAL_IncTick();
  Watchdog::Reload();
  if (!ready) {
    return;
  }
  // An erase holds up the main loop: compute its spectral frames meanwhile.
  if (Flash::Erasing()) {
    HAL_NVIC_SetPendingIRQ(TIM7_IRQn);
  }
  ui.Poll();
  if (!skip_factory_test) {
    factory_test.Poll();
  }
}

void HardFault_Handler() {
  ShowFault();
  while (1);
}

void MemManage_Handler() {
  HardFault_Handler();
}

void BusFault_Handler() {
  HardFault_Handler();
}

void UsageFault_Handler() {
  HardFault_Handler();
}

// TIM7 is unused: its interrupt, at the lowest priority, stands in for the
// main loop while an erase blocks it.
void TIM7_IRQHandler() {
  if (Flash::Erasing()) {
    processor.Buffer();
  }
}

}


bool synth_mode;
bool synth_fade;
int synth_mode_start_time;

GateFlags previous_seed;
uint8_t seed_latch_mode;
bool seed_latch_enabled;
bool fixed_reverb_decay;
stmlib::DelayLine<Codec::Event, 256> event_delay;

#endif  // BEADS_EXTENDED_AUDIO

inline void ProcessNormalization(
    const Codec::Event& event, const Codec::Frame& input) {
  if (normalization_detector.Process(event, input, cv_reader.cv_values())) {
    event_delay.Reset();
  }
}

inline float OliverbControl(const RandomizedParameter& control, float lo, float hi) {
  float value = control.base;
  if (control.has_cv) {
    value += control.attenuverter * control.cv;
  }
  CONSTRAIN(value, lo, hi);
  return value;
}

// The SEED input's delay, for its CV to settle: 2.5 ms, in blocks.
const uint8_t kSeedDelayBlocks = 10;

// The SEED input, delayed: NULL without a cable. Sets high if the input is
// high in the block.
inline GateFlags* ReadSeed(
    const Codec::Event* events, GateFlags* seed, size_t size, bool* high) {
  if (normalization_detector.normalized(NORMALIZATION_DETECTOR_CHANNEL_SEED)) {
    previous_seed = GATE_FLAG_LOW;
    return NULL;
  }
  for (size_t i = 0; i < size; ++i) {
    event_delay.Write(events[i]);
    const bool has_seed = event_delay.Read(size * kSeedDelayBlocks) & Codec::EVENT_SEED;
    previous_seed = seed[i] = ExtractGateFlags(previous_seed, has_seed);
    *high |= has_seed;
  }
  return seed;
}

template<bool play_oliverb, bool extended_reverb, bool play_grain_voice>
inline void ProcessAudio(
    bool manual_delay, bool fixed_decay,
    const Codec::Event* events,
    const Codec::Frame* in,
    Codec::Frame* out,
    size_t size) __attribute__((always_inline));

template<bool play_oliverb, bool extended_reverb, bool play_grain_voice>
inline void ProcessAudio(
    bool manual_delay, bool fixed_decay,
    const Codec::Event* events,
    const Codec::Frame* in,
    Codec::Frame* out,
    size_t size) {
#ifdef PROFILE_INTERRUPT
  ScopedDebugPinToggler toggler;
#endif  // PROFILE_INTERRUPT
#ifdef DWT_CALIBRATION
  dwt_calibration::ScopedBlockTimer calibration_callback;
#endif  // DWT_CALIBRATION
  FloatFrame float_in[kMaxCodecBlockSize];
  FloatFrame float_out[kMaxCodecBlockSize];
  bool freeze[kMaxCodecBlockSize];
  GateFlags seed[kMaxCodecBlockSize];


  // Normalization detection.
  ProcessNormalization(events[size - 1], in[size - 1]);
  
  // CV Reading
  cv_reader.Read();
  for (int i = 0; i < Ui::MIX_PARAMETER_LAST; ++i) {
    ui.ProcessPot(
        Ui::MixParameter(i),
        cv_reader.pot(PotsAdcChannel(POTS_ADC_CHANNEL_FEEDBACK + i)));
  }
  
  // Conversion of events into the right format.
  bool freeze_block = false;
  for (size_t i = 0; i < size; ++i) {
    freeze[i] = ui.freeze_button_state() || (events[i] & Codec::EVENT_FREEZE);
    freeze_block |= freeze[i];
  }
  ui.set_freeze_led_state(freeze_block);
  
  const AttackMode attack_mode = ui.attack_mode();
  if (!play_oliverb && attack_mode != processor.attack_input()->mode()) {
    processor.SetAttacks(attack_mode, ui.attack_threshold());
  }
  // Keep listening while frozen so the first attack after thawing is heard.
  // Only Snap and trigger starts grains while frozen.
  const bool attack_trigger_mode = attack_mode == ATTACK_MODE_SNAP_AND_TRIGGER;
  bool attack_onset = false;
  if (!play_oliverb && attack_mode && !transition.blanking() &&
      !synth_mode && processor.attack_recording() && !play_grain_voice) {
    attack_onset = processor.attack_input()->Process(
        in,
        size,
        1.0f / 2147483648.0f,
        gain_control.peak(),
        processor.sample_rate(),
        normalization_detector.normalized(
            NORMALIZATION_DETECTOR_CHANNEL_AUDIO_LEFT),
        normalization_detector.normalized(
            NORMALIZATION_DETECTOR_CHANNEL_AUDIO_RIGHT));
    if (!freeze_block) {
      processor.SetAttackOnset(attack_onset);
    }
  }
  // Hits add grains apart from SEED, in granular playback only.
  const bool attack_trigger = attack_onset && attack_trigger_mode;
  if (!play_oliverb) {
    processor.set_attack_trigger(attack_trigger);
  }
  bool seed_block = attack_trigger;
  GateFlags* seed_input = ReadSeed(events, seed, size, &seed_block);
  ui.set_seed_led_state(seed_block && !transition.blanking());
  ui.set_overwrite_reserve(play_oliverb || synth_mode || processor.spectral()
      ? 1.0f : processor.overwrite_reserve());
  
  // Conversion of input samples into floats, (with automatic gain control).
  gain_control.Process(
      !transition.blanking(),
      settings.state().gain,
      normalization_detector.normalized(
          NORMALIZATION_DETECTOR_CHANNEL_AUDIO_LEFT),
      normalization_detector.normalized(
          NORMALIZATION_DETECTOR_CHANNEL_AUDIO_RIGHT),
      in,
      float_in,
      size);
  if (transition.Blanking(out, size)) {
    return;
  }
  
  Parameters p;
  p.time.base = cv_reader.pot(POTS_ADC_CHANNEL_TIME);
  p.time.attenuverter = cv_reader.pot(POTS_ADC_CHANNEL_TIME_AMOUNT);
  p.time.has_cv = !normalization_detector.normalized(
      NORMALIZATION_DETECTOR_CHANNEL_TIME_CV);
  p.time.cv = cv_reader.cv(CV_ADC_CHANNEL_TIME);
  
  p.size.base = cv_reader.pot(POTS_ADC_CHANNEL_SIZE);
  p.size.attenuverter = cv_reader.pot(POTS_ADC_CHANNEL_SIZE_AMOUNT);
  p.size.has_cv = !normalization_detector.normalized(
      NORMALIZATION_DETECTOR_CHANNEL_SIZE_CV);
  p.size.cv = cv_reader.cv(CV_ADC_CHANNEL_SIZE);

  p.shape.base = cv_reader.pot(POTS_ADC_CHANNEL_SHAPE);
  p.shape.attenuverter = cv_reader.pot(POTS_ADC_CHANNEL_SHAPE_AMOUNT);
  p.shape.has_cv = !normalization_detector.normalized(
      NORMALIZATION_DETECTOR_CHANNEL_SHAPE_CV);
  p.shape.cv = cv_reader.cv(CV_ADC_CHANNEL_SHAPE);
  
  p.pitch.base = cv_reader.pot(POTS_ADC_CHANNEL_PITCH);
  p.pitch.attenuverter = cv_reader.pot(POTS_ADC_CHANNEL_PITCH_AMOUNT);
  p.pitch.has_cv = !normalization_detector.normalized(
      NORMALIZATION_DETECTOR_CHANNEL_PITCH_CV);
  p.pitch.cv = cv_reader.cv(CV_ADC_CHANNEL_PITCH);
  
  p.monophonic_mode = settings.state().monophonic_mode;

  ModulatedParameter d;
  d.base = cv_reader.pot(POTS_ADC_CHANNEL_DENSITY);
  d.cv = cv_reader.cv(CV_ADC_CHANNEL_DENSITY);
  if (normalization_detector.normalized(
      NORMALIZATION_DETECTOR_CHANNEL_DENSITY_CV)) {
    // Avoid small but annoying modulation due to noise on the density
    // CV input.
    d.cv = 0.0f;
  }

  const bool width_assigned = settings.width_assigned();
  const bool diffusion_assigned = settings.diffusion_assigned();
  const bool mix_assigned = !width_assigned && !diffusion_assigned;
  const float assign_cv = cv_reader.cv(CV_ADC_CHANNEL_ASSIGN) - 0.002f;
  float mix_parameter[Ui::MIX_PARAMETER_LAST];
  for (int i = 0; i < Ui::MIX_PARAMETER_LAST; ++i) {
    float base = ui.mix_parameter(Ui::MixParameter(i)) * 1.005f;
    float amount = mix_assigned &&
        settings.state().assignable_cv_destination == 3
        ? float(settings.state().assignable_cv_amount[i]) / 256.0f
        : (mix_assigned &&
            settings.state().assignable_cv_destination == i ? 1.0f : 0.0f);
    mix_parameter[i] = base + \
        assign_cv * amount;
    CONSTRAIN(mix_parameter[i], 0.0f, 1.0f);
  }

  const float stereo_width = ModulatedStereoWidth(
      ui.stereo_width(), width_assigned ? assign_cv : 0.0f);

  Processor::MixParameters m;
  m.feedback = mix_parameter[Ui::MIX_PARAMETER_FEEDBACK];
  m.dry_wet = mix_parameter[Ui::MIX_PARAMETER_DRY_WET];
  m.reverb_amount = mix_parameter[Ui::MIX_PARAMETER_REVERB];
  m.output_gate = settings.state().gate_output_mode;

  SeedButtonState seed_button_state = ui.seed_button_locked()
      ? SEED_BUTTON_STATE_LOCKED
      : (ui.seed_button_state() ? SEED_BUTTON_STATE_ON : SEED_BUTTON_STATE_OFF);
  
  // Only a patched cable gives a SEED input.
  if (seed_latch_enabled && seed_input &&
      seed_button_state == SEED_BUTTON_STATE_LOCKED) {
    if (seed_latch_mode == 1) {
      seed_input = NULL;
      ui.set_seed_led_state(attack_trigger);
    } else {
      seed_button_state = SeedButtonState(
          SEED_BUTTON_STATE_IGNORE + seed_latch_mode - 1);
    }
  }

  if (ui.trim_flag()) {
    if (!play_oliverb && !processor.spectral()) {
      processor.Trim();
    }
    ui.ClearTrimFlag();
  }
  // Fade to silence before changing delay topology in the shared buffer,
  // and before main swaps the engine, which waits for FREEZE to be released.
  const bool requested_style = play_oliverb || extended_reverb
      ? transition.clouds_style() : ui.clouds_style();
  const bool engine_change = (play_oliverb
      ? ui.processor_mode() != PROCESSOR_OLIVERB
      : ui.spectral() != processor.spectral()) &&
      !ui.should_ignore_state_change();
  if (transition.Hold(requested_style, engine_change, &processor, &synth,
      &plaits_synth, &rings_synth, seed_input, out, size)) {
    return;
  }
#ifdef DWT_CALIBRATION
  if (!play_oliverb && dwt_calibration::stats.synthetic) {
    dwt_calibration::PrepareSynthetic(
        &processor, delay_buffer_1, sizeof(delay_buffer_1),
        delay_buffer_2, sizeof(delay_buffer_2), reverb_buffer,
        sizeof(reverb_buffer) / sizeof(reverb_buffer[0]),
        transition.reverb_character(), &synth_mode, &p, &d, &m, &seed_button_state,
        &seed_input, seed, freeze, float_in, size, &calibration_callback);
    active_processor_mode = processor.spectral()
        ? PROCESSOR_SPECTRAL : PROCESSOR_GRANULAR;
  }
#endif  // DWT_CALIBRATION
  if (!play_oliverb) {
    processor.set_output_limiter_mode(ui.output_limiter_mode());
    synth.set_output_limiter_mode(ui.output_limiter_mode());
  }
  if (play_oliverb) {
    Oliverb::Controls controls;
    controls.pre_delay = 0.018f + 0.132f * OliverbControl(p.time, 0.0f, 1.0f);
    controls.size = OliverbControl(p.size, 0.0f, 1.0f);
    controls.pitch = OliverbControl(p.pitch, -24.0f, 24.0f);
    controls.decay = d.value();
    controls.texture = OliverbControl(p.shape, 0.0f, 1.0f);
    controls.diffusion = settings.diffusion_set() ? settings.diffusion() : 0.5f;
    if (diffusion_assigned) {
      controls.diffusion += assign_cv;
      CONSTRAIN(controls.diffusion, 0.0f, 1.0f);
    }
    controls.mod_rate = m.feedback;
    controls.mod_depth = m.reverb_amount;
    controls.mix = m.dry_wet;
#ifdef DWT_CALIBRATION
    const uint32_t calibration_start = dwt_calibration::Read();
#endif  // DWT_CALIBRATION
    oliverb.Process(controls, freeze, float_in, float_out, size);
    oliverb_limiter.ProcessOutput(float_out, size, ui.output_limiter_mode(),
        float(kOliverbSampleRate));
    if (m.output_gate) {
      for (size_t i = 0; i < size; ++i) {
        float_out[i].l = (float_out[i].l + float_out[i].r) * 0.5f;
        float_out[i].r = 0.0f;
      }
    }
#ifdef DWT_CALIBRATION
    dwt_calibration::Record(dwt_calibration::BRACKET_INNER,
        dwt_calibration::Read() - calibration_start);
#endif  // DWT_CALIBRATION
  } else if (synth_mode && transition.playing_synth() == SYNTH_SILENT) {
    FloatFrame silence;
    silence = 0.0f;
    fill(&float_out[0], &float_out[size], silence);
  } else if (synth_mode && transition.playing_synth() == SYNTH_RINGS) {
    rings_synth.set_output_limiter_mode(ui.output_limiter_mode());
    rings_synth.set_pitch_scale(ui.pitch_scale());
    rings_synth.set_stereo_width(stereo_width, ui.stereo_width() != 0);
#ifdef DWT_CALIBRATION
    const uint32_t calibration_start = dwt_calibration::Read();
#endif  // DWT_CALIBRATION
    if (extended_reverb) {
      rings_synth.RenderCharacter(seed_button_state, seed_input, freeze,
          Synth::Resolution(settings.state().media), d, p, m, float_out, size);
    } else if (fixed_decay) {
      rings_synth.RenderFixedDecay(
          seed_button_state,
          seed_input,
          freeze,
          Synth::Resolution(settings.state().media),
          d, p, m,
          float_out, size);
    } else {
      rings_synth.Render(
          seed_button_state,
          seed_input,
          freeze,
          Synth::Resolution(settings.state().media),
          d, p, m,
          float_out, size);
    }
#ifdef DWT_CALIBRATION
    dwt_calibration::Record(dwt_calibration::BRACKET_INNER,
        dwt_calibration::Read() - calibration_start);
#endif  // DWT_CALIBRATION
  } else if (synth_mode && transition.playing_synth() == SYNTH_PLAITS) {
    plaits_synth.set_output_limiter_mode(ui.output_limiter_mode());
    plaits_synth.set_pitch_scale(ui.pitch_scale());
    plaits_synth.set_stereo_width(stereo_width, ui.stereo_width() != 0);
#ifdef DWT_CALIBRATION
    const uint32_t calibration_start = dwt_calibration::Read();
#endif  // DWT_CALIBRATION
    if (extended_reverb) {
      plaits_synth.RenderCharacter(seed_button_state, seed_input, freeze,
          Synth::Resolution(settings.state().media), d, p, m, float_out, size);
    } else if (fixed_decay) {
      plaits_synth.RenderFixedDecay(
          seed_button_state,
          seed_input,
          freeze,
          Synth::Resolution(settings.state().media),
          d, p, m,
          float_out, size);
    } else {
      plaits_synth.Render(
          seed_button_state,
          seed_input,
          freeze,
          Synth::Resolution(settings.state().media),
          d, p, m,
          float_out, size);
    }
#ifdef DWT_CALIBRATION
    dwt_calibration::Record(dwt_calibration::BRACKET_INNER,
        dwt_calibration::Read() - calibration_start);
#endif  // DWT_CALIBRATION
  } else if (synth_mode) {
    synth.set_pitch_scale(ui.pitch_scale());
    synth.set_random_intervals(ui.random_intervals());
    synth.set_stereo_width(stereo_width, ui.stereo_width() != 0);
    synth.LimitGrainInterval();
#ifdef DWT_CALIBRATION
    const uint32_t calibration_start = dwt_calibration::Read();
#endif  // DWT_CALIBRATION
    if (extended_reverb) {
      synth.RenderCharacter(seed_button_state, seed_input, freeze,
          Synth::Resolution(settings.state().media), d, p, m, float_out, size);
    } else if (fixed_decay) {
      synth.RenderFixedDecay(
          seed_button_state,
          seed_input,
          freeze,
          Synth::Resolution(settings.state().media),
          d, p, m,
          float_out, size);
    } else {
      synth.Render(
          seed_button_state,
          seed_input,
          freeze,
          Synth::Resolution(settings.state().media),
          d, p, m,
          float_out, size);
    }
#ifdef DWT_CALIBRATION
    dwt_calibration::Record(dwt_calibration::BRACKET_INNER,
        dwt_calibration::Read() - calibration_start);
#endif  // DWT_CALIBRATION
  } else {
    // One read per block: SysTick may change it, and the voice and the
    // grains share it.
    const PitchScale pitch_scale = ui.pitch_scale();
    if (play_grain_voice) {
      // The voice replaces the input.
      grain_voice.Render(&p, processor.delay_active(), pitch_scale,
          float_in, size);
#ifdef TEST
      if (test_voice_rendered) {
        test_voice_rendered();
      }
#endif  // TEST
    }
    processor.set_pitch_scale(pitch_scale);
    processor.set_random_intervals(ui.random_intervals());
    processor.set_stereo_width(stereo_width, ui.stereo_width() != 0);
    processor.LimitGrainInterval();
    processor.set_delay_mode(ui.delay_mode());
    processor.set_evolving_feedback(ui.evolving_feedback());
    float diffusion = settings.diffusion_set()
        ? settings.diffusion()
        : (transition.clouds_style() ? kCloudsDiffusion : 0.0f);
    if (diffusion_assigned) {
      diffusion += assign_cv;
      CONSTRAIN(diffusion, 0.0f, 1.0f);
    }
    processor.set_diffusion(diffusion);
#ifdef DWT_CALIBRATION
    const uint32_t calibration_start = dwt_calibration::Read();
#endif  // DWT_CALIBRATION
    if (extended_reverb) {
      const bool manual = settings.profile().entry(FEATURE_MANUAL_DELAY).action;
      processor.ProcessCharacter(manual, ui.manual_delay_requested(),
          seed_button_state, seed_input, freeze, d, p, m,
          float_in, float_out, size);
    } else if (manual_delay) {
      if (fixed_decay) {
        processor.ProcessManualDelayFixedDecay(ui.manual_delay_requested(),
            seed_button_state, seed_input, freeze, d, p, m,
            float_in, float_out, size);
      } else {
        processor.ProcessManualDelay(ui.manual_delay_requested(),
            seed_button_state, seed_input, freeze, d, p, m,
            float_in, float_out, size);
      }
    } else {
      if (fixed_decay) {
        processor.ProcessFixedDecay(
            seed_button_state,
            seed_input,
            freeze,
            d, p, m,
            float_in,
            float_out, size);
      } else {
        processor.Process(
            seed_button_state,
            seed_input,
            freeze,
            d, p, m,
            float_in,
            float_out, size);
      }
    }
#ifdef DWT_CALIBRATION
    dwt_calibration::Record(dwt_calibration::BRACKET_INNER,
        dwt_calibration::Read() - calibration_start);
#endif  // DWT_CALIBRATION
  }
  
  transition.Apply(float_out, size);

  // Conversion of output samples into integers.
  for (size_t i = 0; i < size; ++i) {
    float l = float_out[i].l;
    float r = float_out[i].r;
    CONSTRAIN(l, -1.0f, 0.999999f);
    CONSTRAIN(r, -1.0f, 0.999999f);
    if (fabsf(l) > 0.01f || fabsf(r) > 0.01f) {
      synth_mode_start_time = 0;
    }
    out[i].l = static_cast<int32_t>(l * 2147483648.0f);
    out[i].r = static_cast<int32_t>(r * 2147483648.0f);
  }
}

inline void ApplySynthLevel(
    Codec::Frame* out, size_t size, int32_t divisor) {
  if (settings.state().gate_output_mode) {
    for (size_t i = 0; i < size; ++i) {
      out[i].l /= divisor;
    }
  } else {
    for (size_t i = 0; i < size; ++i) {
      out[i].l /= divisor;
      out[i].r /= divisor;
    }
  }
}

#ifndef BEADS_EXTENDED_AUDIO
void Process(
    const Codec::Event* events,
    const Codec::Frame* in,
    Codec::Frame* out,
    size_t size) {
  const bool manual_delay =
      !synth_mode && settings.profile().entry(FEATURE_MANUAL_DELAY).action;
  ProcessAudio<false, false, false>(manual_delay, fixed_reverb_decay,
      events, in, out, size);
}

#ifdef DWT_CALIBRATION
void ProcessCalibrationSynth(
    const Codec::Event* events,
    const Codec::Frame* in,
    Codec::Frame* out,
    size_t size) {
  ProcessAudio<false, false, false>(false, fixed_reverb_decay, events, in, out, size);
}
#endif  // DWT_CALIBRATION

#endif  // BEADS_EXTENDED_AUDIO

#if defined(BEADS_GRAIN_AUDIO)

// The grains record grain_voice. Apart from the other callbacks, so that
// theirs compile as before.
void ProcessGrainVoice(
    const Codec::Event* events, const Codec::Frame* in,
    Codec::Frame* out, size_t size) {
  const bool manual_delay =
      settings.profile().entry(FEATURE_MANUAL_DELAY).action;
  ProcessAudio<false, false, true>(manual_delay, fixed_reverb_decay,
      events, in, out, size);
}

void ProcessGrainVoiceExtended(
    const Codec::Event* events, const Codec::Frame* in,
    Codec::Frame* out, size_t size) {
  ProcessAudio<false, true, true>(false, false, events, in, out, size);
}

#elif defined(BEADS_EXTENDED_AUDIO)

void ProcessOliverb(
    const Codec::Event* events, const Codec::Frame* in,
    Codec::Frame* out, size_t size) {
  ProcessAudio<true, false, false>(false, false, events, in, out, size);
}

float AbyssPitchPosition() {
  return 2.0f * cv_reader.raw_pot(POTS_ADC_CHANNEL_PITCH) - 1.0f;
}

RandomizedParameter AbyssParameter(PotsAdcChannel knob,
    PotsAdcChannel amount, CvAdcChannel cv,
    NormalizationDetectorChannel channel) {
  RandomizedParameter parameter;
  parameter.base = cv_reader.pot(knob);
  parameter.attenuverter = cv_reader.pot(amount);
  parameter.has_cv = !normalization_detector.normalized(channel);
  parameter.cv = cv_reader.cv(cv);
  return parameter;
}

// FEEDBACK, DRY/WET and REVERB with the assignable CV, routed by one read of
// its destination and amounts: SysTick changes them while this runs.
void AbyssMixes(float cv, float* mix) {
  uint8_t amounts[Ui::MIX_PARAMETER_LAST];
  // Masked, so that the destination and amounts are from one SysTick update.
  const uint32_t primask = __get_PRIMASK();
  __disable_irq();
  const uint8_t destination = ui.abyss_cv_destination();
  memcpy(amounts, settings.state().assignable_cv_amount, sizeof(amounts));
  __set_PRIMASK(primask);
  for (int i = 0; i < Ui::MIX_PARAMETER_LAST; ++i) {
    const float amount = destination == 3
        ? float(amounts[i]) / 256.0f : float(destination == i);
    mix[i] = ui.mix_parameter(Ui::MixParameter(i)) * 1.005f + cv * amount;
    CONSTRAIN(mix[i], 0.0f, 1.0f);
  }
}

void RenderAbyss(
    const bool* freeze, const FloatFrame* input, FloatFrame* output,
    size_t size);
void RenderResonestor(
    bool button, bool hold_tuning, const bool* trigger, const bool* notice,
    const bool* freeze, const FloatFrame* input, FloatFrame* output,
    size_t size);

// The SEED jack and button before their delays, and the samples until the
// last rising edge of each is heard. The delayed jack can be dropped by
// unpatching; the button cannot.
bool seed_jack;
bool seed_button;
bool button_delay[kSeedDelayBlocks];
uint8_t button_delay_ptr;
uint16_t jack_pending;
uint16_t button_pending;

// The callback of a dedicated processor: Abyss or the Resonestor. The mode
// changes only while the codec is paused.
void ProcessDedicated(
    const Codec::Event* events,
    const Codec::Frame* in,
    Codec::Frame* codec_out,
    size_t size) {
#ifdef PROFILE_INTERRUPT
  ScopedDebugPinToggler toggler;
#endif  // PROFILE_INTERRUPT
#ifdef DWT_CALIBRATION
  dwt_calibration::ScopedBlockTimer calibration_callback;
#endif  // DWT_CALIBRATION
  FloatFrame input[kMaxCodecBlockSize];
  FloatFrame output[kMaxCodecBlockSize];
  bool freeze[kMaxCodecBlockSize];
  ProcessNormalization(events[size - 1], in[size - 1]);
  cv_reader.Read();
  for (int i = 0; i < Ui::MIX_PARAMETER_LAST; ++i) {
    ui.ProcessPot(Ui::MixParameter(i), cv_reader.pot(
        PotsAdcChannel(POTS_ADC_CHANNEL_FEEDBACK + i)));
  }

  bool frozen = false;
  const bool freeze_button = ui.freeze_button_state();
  for (size_t i = 0; i < size; ++i) {
    freeze[i] = freeze_button || (events[i] & Codec::EVENT_FREEZE);
    frozen |= freeze[i];
  }
  ui.set_freeze_led_state(frozen);
  GateFlags seed[kMaxCodecBlockSize];
  bool seeded = false;
  const bool patched = ReadSeed(events, seed, size, &seeded) != NULL;
  // The button is delayed as the jack is, so that every pluck has 2.5 ms of
  // notice.
  const bool pressed = ui.seed_button_state();
  if (pressed && !seed_button) {
    button_pending = size * kSeedDelayBlocks;
  }
  seed_button = pressed;
  const bool button = button_delay[button_delay_ptr];
  button_delay[button_delay_ptr] = pressed;
  button_delay_ptr = (button_delay_ptr + 1) % kSeedDelayBlocks;
  if (!patched) {
    seed_jack = false;
    jack_pending = 0;
  }
  bool notice[kMaxCodecBlockSize];
  bool hold_tuning = false;
  bool gate = false;
  for (size_t i = 0; i < size; ++i) {
    if (patched) {
      const bool high = events[i] & Codec::EVENT_SEED;
      if (high && !seed_jack) {
        // event_delay returns this sample one short of the whole delay.
        jack_pending = size * kSeedDelayBlocks - 1;
      }
      seed_jack = high;
      gate |= high;
    }
    notice[i] = jack_pending || button_pending;
    hold_tuning |= notice[i];
    if (jack_pending) {
      --jack_pending;
    }
    if (button_pending) {
      --button_pending;
    }
  }
  // The LED shows the jack, ahead of the delayed event.
  ui.set_seed_led_state(gate && !transition.blanking());
  ui.set_overwrite_reserve(1.0f);

  gain_control.Process(
      !transition.blanking(), settings.state().gain,
      normalization_detector.normalized(
          NORMALIZATION_DETECTOR_CHANNEL_AUDIO_LEFT),
      normalization_detector.normalized(
          NORMALIZATION_DETECTOR_CHANNEL_AUDIO_RIGHT),
      in, input, size);
  if (transition.Blanking(codec_out, size)) {
    return;
  }

  ui.ClearTrimFlag();
  const bool change = ui.processor_mode() != active_processor_mode &&
      !ui.should_ignore_state_change();
  if (transition.Hold(transition.clouds_style(), change, &processor, &synth,
      &plaits_synth, &rings_synth, NULL, codec_out, size)) {
    return;
  }

  if (active_processor_mode == PROCESSOR_RESONESTOR) {
    bool trigger[kMaxCodecBlockSize];
    for (size_t i = 0; i < size; ++i) {
      trigger[i] = patched && (seed[i] & GATE_FLAG_HIGH);
    }
    RenderResonestor(button, hold_tuning, trigger, notice, freeze,
        input, output, size);
  } else {
    RenderAbyss(freeze, input, output, size);
  }
  abyss_limiter.ProcessOutput(
      output, size, ui.output_limiter_mode(), processor.sample_rate());
  transition.Apply(output, size);

  const bool gate_output = settings.state().gate_output_mode;
  for (size_t i = 0; i < size; ++i) {
    float left = output[i].l;
    float right = output[i].r;
    if (gate_output) {
      left = (left + right) * 0.5f;
      right = 0.0f;
    }
    CONSTRAIN(left, -1.0f, 0.999999f);
    CONSTRAIN(right, -1.0f, 0.999999f);
    codec_out[i].l = int32_t(left * 2147483648.0f);
    codec_out[i].r = int32_t(right * 2147483648.0f);
  }
}

void RenderAbyss(
    const bool* freeze, const FloatFrame* input, FloatFrame* output,
    size_t size) {
  Abyss::Controls controls;
  controls.room = AbyssParameter(POTS_ADC_CHANNEL_TIME,
      POTS_ADC_CHANNEL_TIME_AMOUNT, CV_ADC_CHANNEL_TIME,
      NORMALIZATION_DETECTOR_CHANNEL_TIME_CV)
      .value(&abyss_modulation[0], size, 1.0f, true);
  controls.decay = AbyssParameter(POTS_ADC_CHANNEL_SIZE,
      POTS_ADC_CHANNEL_SIZE_AMOUNT, CV_ADC_CHANNEL_SIZE,
      NORMALIZATION_DETECTOR_CHANNEL_SIZE_CV)
      .value(&abyss_modulation[1], size, 1.0f, true);
  controls.drift = AbyssParameter(POTS_ADC_CHANNEL_SHAPE,
      POTS_ADC_CHANNEL_SHAPE_AMOUNT, CV_ADC_CHANNEL_SHAPE,
      NORMALIZATION_DETECTOR_CHANNEL_SHAPE_CV)
      .value(&abyss_modulation[2], size, 1.0f, true);
  ModulatedParameter diffusion;
  diffusion.base = cv_reader.pot(POTS_ADC_CHANNEL_DENSITY);
  diffusion.cv = normalization_detector.normalized(
      NORMALIZATION_DETECTOR_CHANNEL_DENSITY_CV)
      ? 0.0f : cv_reader.cv(CV_ADC_CHANNEL_DENSITY);
  controls.diffusion = diffusion.value();
  const float cv = cv_reader.cv(CV_ADC_CHANNEL_ASSIGN) - 0.002f;
  float mix[Ui::MIX_PARAMETER_LAST];
  AbyssMixes(cv, mix);
  controls.gravity = mix[Ui::MIX_PARAMETER_FEEDBACK];
  RandomizedParameter pitch = AbyssParameter(POTS_ADC_CHANNEL_PITCH,
      POTS_ADC_CHANNEL_PITCH_AMOUNT, CV_ADC_CHANNEL_PITCH,
      NORMALIZATION_DETECTOR_CHANNEL_PITCH_CV);
  pitch.base = AbyssPitchPosition() * 24.0f;
  controls.pitch =
      pitch.value(&abyss_modulation[3], size, 24.0f, false) / 24.0f;
  // The knob and its walk can add to twice the range.
  CONSTRAIN(controls.pitch, -1.0f, 1.0f);
  controls.tone = mix[Ui::MIX_PARAMETER_REVERB];
  controls.mix = mix[Ui::MIX_PARAMETER_DRY_WET];

#ifdef DWT_CALIBRATION
  const uint32_t start = dwt_calibration::Read();
#endif  // DWT_CALIBRATION
  abyss.Process(controls, freeze, input, output, size);
#ifdef DWT_CALIBRATION
  dwt_calibration::Record(dwt_calibration::BRACKET_INNER,
      dwt_calibration::Read() - start);
#endif  // DWT_CALIBRATION
}

// PITCH is V/oct with its attenurandomizer clockwise; [M] as in Abyss. The
// randomness is drawn at each pluck: a value per block would be noise.
void RenderResonestor(
    bool button, bool hold_tuning, const bool* trigger, const bool* notice,
    const bool* freeze, const FloatFrame* input, FloatFrame* output,
    size_t size) {
  Resonestor::Controls controls;
  controls.button = button;
  controls.hold_tuning = hold_tuning;
  RandomizedParameter* random = controls.random;
  random[Resonestor::RANDOM_PITCH] = AbyssParameter(POTS_ADC_CHANNEL_PITCH,
      POTS_ADC_CHANNEL_PITCH_AMOUNT, CV_ADC_CHANNEL_PITCH,
      NORMALIZATION_DETECTOR_CHANNEL_PITCH_CV);
  random[Resonestor::RANDOM_CHORD] = AbyssParameter(POTS_ADC_CHANNEL_SIZE,
      POTS_ADC_CHANNEL_SIZE_AMOUNT, CV_ADC_CHANNEL_SIZE,
      NORMALIZATION_DETECTOR_CHANNEL_SIZE_CV);
  random[Resonestor::RANDOM_DAMPING] = AbyssParameter(POTS_ADC_CHANNEL_SHAPE,
      POTS_ADC_CHANNEL_SHAPE_AMOUNT, CV_ADC_CHANNEL_SHAPE,
      NORMALIZATION_DETECTOR_CHANNEL_SHAPE_CV);
  random[Resonestor::RANDOM_BURST] = AbyssParameter(POTS_ADC_CHANNEL_TIME,
      POTS_ADC_CHANNEL_TIME_AMOUNT, CV_ADC_CHANNEL_TIME,
      NORMALIZATION_DETECTOR_CHANNEL_TIME_CV);
  controls.pitch = Resonestor::Steady(random[Resonestor::RANDOM_PITCH]);
  controls.chord = Resonestor::Steady(random[Resonestor::RANDOM_CHORD]);
  controls.damping = Resonestor::Steady(random[Resonestor::RANDOM_DAMPING]);
  controls.burst = Resonestor::Steady(random[Resonestor::RANDOM_BURST]);
  ModulatedParameter decay;
  decay.base = cv_reader.pot(POTS_ADC_CHANNEL_DENSITY);
  decay.cv = normalization_detector.normalized(
      NORMALIZATION_DETECTOR_CHANNEL_DENSITY_CV)
      ? 0.0f : cv_reader.cv(CV_ADC_CHANNEL_DENSITY);
  controls.decay = decay.value();
  const float cv = cv_reader.cv(CV_ADC_CHANNEL_ASSIGN) - 0.002f;
  float mix[Ui::MIX_PARAMETER_LAST];
  AbyssMixes(cv, mix);
  controls.harmonics = mix[Ui::MIX_PARAMETER_FEEDBACK];
  controls.spread = mix[Ui::MIX_PARAMETER_REVERB];
  controls.mix = mix[Ui::MIX_PARAMETER_DRY_WET];

#ifdef DWT_CALIBRATION
  const uint32_t start = dwt_calibration::Read();
#endif  // DWT_CALIBRATION
  resonestor.Process(
      controls, trigger, notice, freeze, input, output, size);
#ifdef DWT_CALIBRATION
  dwt_calibration::Record(dwt_calibration::BRACKET_INNER,
      dwt_calibration::Read() - start);
#endif  // DWT_CALIBRATION
}

void ProcessExtendedReverb(
    const Codec::Event* events, const Codec::Frame* in,
    Codec::Frame* out, size_t size) {
  ProcessAudio<false, true, false>(false, false, events, in, out, size);
  if (synth_mode) {
    const uint8_t level = settings.FeatureValue(FEATURE_SYNTH_LEVEL);
    if (level) {
      ApplySynthLevel(out, size, 1 << level);
    }
  }
}

#else

void ProcessOliverb(
    const Codec::Event*, const Codec::Frame*, Codec::Frame*, size_t);
void ProcessDedicated(
    const Codec::Event*, const Codec::Frame*, Codec::Frame*, size_t);
void ProcessExtendedReverb(
    const Codec::Event*, const Codec::Frame*, Codec::Frame*, size_t);
float AbyssPitchPosition();
void ProcessGrainVoice(
    const Codec::Event*, const Codec::Frame*, Codec::Frame*, size_t);
void ProcessGrainVoiceExtended(
    const Codec::Event*, const Codec::Frame*, Codec::Frame*, size_t);

// Selected only for synth profiles with an output trim.
void ProcessSynthLevel(
    const Codec::Event* events,
    const Codec::Frame* in,
    Codec::Frame* out,
    size_t size) {
#ifdef DWT_CALIBRATION
  ProcessCalibrationSynth(events, in, out, size);
#else
  Process(events, in, out, size);
#endif  // DWT_CALIBRATION
  const int32_t divisor = 1 << settings.FeatureValue(FEATURE_SYNTH_LEVEL);
  ApplySynthLevel(out, size, divisor);
}

Codec::FillBufferCallback AudioCallback(bool synth) {
  if (DedicatedProcessor(active_processor_mode)) {
    return &ProcessDedicated;
  }
  if (oliverb_mode) {
    return &ProcessOliverb;
  }
  if (grain_voice_playing) {
    return transition.reverb_character() > REVERB_CLOUDS
        ? &ProcessGrainVoiceExtended : &ProcessGrainVoice;
  }
  if (transition.reverb_character() > REVERB_CLOUDS) {
    return &ProcessExtendedReverb;
  }
  if (synth && settings.FeatureValue(FEATURE_SYNTH_LEVEL)) {
    return &ProcessSynthLevel;
  }
#ifdef DWT_CALIBRATION
  // Synthetic preparation can clear synth_mode while this callback is active.
  if (synth) {
    return &ProcessCalibrationSynth;
  }
#endif  // DWT_CALIBRATION
  return &Process;
}

// The quality's input clipping, also kept by Oliverb.
GainControl::SoftClippingMode SoftClipping(Processor::Media media) {
  return media == Processor::MEDIA_DIRTY_TAPE
      ? GainControl::SOFT_CLIPPING_MODE_ON
      : (media == Processor::MEDIA_CLEAN_TAPE
            ? GainControl::SOFT_CLIPPING_MODE_DYNAMIC
            : GainControl::SOFT_CLIPPING_MODE_OFF);
}

void ConfigureAndStartCodec(bool new_synth_mode, bool reset_gain_control,
    bool new_grain_voice = false) {
  const Processor::Media media = oliverb_mode ? oliverb_media : processor.media();
  const int sr = new_synth_mode ? 48000
      : oliverb_mode ? kOliverbSampleRate : int(processor.sample_rate());
  if (new_synth_mode && background_buffer_backup.saving()) {
    background_buffer_backup.Process(false);
  }
  if (new_synth_mode != synth_mode) {
    transition.EndClockTracking();
  }
  synth_mode = new_synth_mode;
  // Into or out of the voice only: a quality change keeps it, as stock does.
  if (new_grain_voice != grain_voice_playing) {
    processor.ClearHistory();
  }
  grain_voice_playing = new_grain_voice;
  ui.set_grain_voice(new_grain_voice);
  synth_fade = false;
  synth_mode_start_time = 0;
  if (synth_mode) {
    // Start with Rings when selected, otherwise prepare Plaits' bank.
    transition.TakeBank(transition.playing_synth() == SYNTH_RINGS
        ? SYNTH_RINGS : SYNTH_PLAITS);
  } else if (!oliverb_mode) {
    // The granular processor's Configure clears the bank.
    transition.set_bank_owner(SYNTH_SILENT);
  }

  gain_control.Init(float(sr), SoftClipping(media), reset_gain_control);
  normalization_detector.Init(sr == 48000 ? 2 : (sr == 32000 ? 3 : 4));
  event_delay.Init();

  if (DedicatedProcessor(active_processor_mode)) {
    processor.ResetDelayTransition();
    processor.ClearReverb();
    if (active_processor_mode == PROCESSOR_ABYSS) {
      abyss.Init(delay_buffer_1, delay_buffer_2, float(sr));
      for (int i = 0; i < 4; ++i) {
        abyss_modulation[i].Init(1.01f / float(sr));
      }
    } else {
      resonestor.Init(reinterpret_cast<float*>(delay_buffer_1), float(sr));
    }
    abyss_limiter.Init(
        1.0f / (float(sr) * kReverbLimiterRelease), kReverbLimiterThreshold);
  }
  const bool dedicated_reverb =
      oliverb_mode || DedicatedProcessor(active_processor_mode);
  processor.set_suspended(dedicated_reverb);
  // The voice's tape is never saved; a refused thaw save is still retried.
  background_buffer_backup.set_suspended(dedicated_reverb || new_grain_voice);
  background_buffer_backup.RestartFreezeTimer();
  if (transition.reverb_character() > REVERB_CLOUDS) {
    processor.ResetReverbCharacter();
  }
  transition.Start(sr, AudioCallback(new_synth_mode), true);
  ui.ObserveProcessor(
      ProcessorMode(active_processor_mode), transition.busy());
}

void SwapPaused(SynthEngine owner, SynthEngine playing) {
  transition.SwapPaused(owner, playing, AudioCallback(synth_mode));
}

// The voice takes the place of the Plaits synth in Granular.
bool GrainVoiceWanted() {
  return grain_voice_available &&
      EffectiveSynth(ui.synth(), playable_synths) == SYNTH_PLAITS &&
      ui.processor_mode() == PROCESSOR_GRANULAR;
}

// Codec paused: the synth, or the voice recorded in mono Sunny tape on a
// cleared tape. The requested quality stays saved for the exit.
void StartSelfPlay(bool voice) {
  if (!voice) {
    ConfigureAndStartCodec(true, true);
    return;
  }
  if (background_buffer_backup.saving()) {
    background_buffer_backup.Process(false);
  }
  // A FREEZE raised since the start was allowed keeps the recording: the
  // paused grains resume and the wait starts again.
  if (ui.freeze_button_state() || freeze_input.Read()) {
    synth_fade = false;
    synth_mode_start_time = 0;
    transition.Resume(AudioCallback(false));
    return;
  }
  processor.Configure(Processor::MEDIA_CLEAN_TAPE, true);
  grain_voice.Start(grain_voice_ram);
  ConfigureAndStartCodec(false, true, true);
}

void Init() {
#ifdef PLAITS_BLOBS
  // Its state is not loaded: seed it with stmlib's initial value.
  Random::Seed(0x21);
#endif  // PLAITS_BLOBS
  System sys;
  sys.Init(true);
  HAL_NVIC_SetPriority(TIM7_IRQn, 15, 0);
  HAL_NVIC_EnableIRQ(TIM7_IRQn);
#ifdef DWT_CALIBRATION
  dwt_calibration::Init();
#endif  // DWT_CALIBRATION

  Watchdog::Start();
  freeze_input.Init();
  seed_input.Init();
  codec.Init();

  cv_reader.Init(&settings);
  calibrator.Init(&settings, &cv_reader, &normalization_detector);
  
  uint8_t* delay_buffers[3];
  delay_buffers[0] = delay_buffer_1;
  delay_buffers[1] = delay_buffer_1 + (256 * 1024);
  delay_buffers[2] = delay_buffer_2;
  
  processor.Init(delay_buffers, reverb_buffer);
  synth.Init(reverb_buffer);
  plaits_synth.Init(reverb_buffer);
  rings_synth.Init(reverb_buffer);
  grain_voice.Init();
  grain_voice_playing = false;
  playable_synths = SynthMask(true, true, false);
  transition.Init(&codec, &processor, &synth, &plaits_synth, &rings_synth,
      &ui, delay_buffer_1, kBank0Size);
  background_buffer_backup.Init(&processor, &settings);

  ui.Init(&settings, &gain_control, &calibrator, &background_buffer_backup);
  
  factory_test.Init(
      &cv_reader,
      &normalization_detector,
      &calibrator,
      &ui.switches());
  
  gain_control.Init(48000.0f, GainControl::SOFT_CLIPPING_MODE_OFF, true);

  // The sample Ui::Init took: a held SEED starts its history pressed.
  const bool recovery_mode = ui.switches().pressed(SWITCH_SEED);
  boot_stage = BOOT_STAGE_SETTINGS;
  const bool freshly_baked = !settings.Init(recovery_mode);
  ui.LoadOptions();
  boot_stage = BOOT_STAGE_SOUNDS;
  if (settings.repair() != STORAGE_REPAIR_NONE) {
    background_buffer_backup.EraseDamagedSectors();
  }
  if (settings.FeatureValue(FEATURE_TIME_CV_RANGE)) {
    cv_reader.UseFineTimeCv(
        settings.persistent_data().adc_calibration[CV_ADC_CHANNEL_TIME]);
  }
  fixed_reverb_decay = Reverb::InitFixedDecay(
      settings.FeatureValue(FEATURE_REVERB_DECAY));
  Reverb::set_full_wet(settings.FeatureValue(FEATURE_REVERB_FULL_WET));
  if (ui.clouds_style()) {
    transition.set_clouds_style(true);
    processor.SetCloudsStyle(true);
    synth.SetCloudsStyle(true, true);
    plaits_synth.SetCloudsStyle(true, true);
    rings_synth.SetCloudsStyle(true, true);
  }
#ifdef PLAITS_BLOBS
  RegionLoader region_loader;
  const Profile& profile = settings.profile();
  playable_synths = region_loader.Load(profile, kBank0Size, &plaits_region);
  integrated_waves = plaits_region.waves();
  rings_synth.set_blob(playable_synths & (1 << SYNTH_RINGS)
      ? plaits_region.synth_blob() : NULL);
  plaits_synth.set_bank_table(profile.plaits_banks());
  plaits_synth.set_region(&plaits_region);
  grain_voice.set_region(&plaits_region);
  grain_voice_available = settings.FeatureValue(FEATURE_GRAIN_VOICE) &&
      plaits_region.has_blob(kGrainVoiceModel);
#else
  grain_voice_available = settings.FeatureValue(FEATURE_GRAIN_VOICE);
#endif  // PLAITS_BLOBS
  ui.set_playable_synths(playable_synths);
  transition.set_playing_synth(EffectiveSynth(ui.synth(), playable_synths));
  ui.set_playing_synth(transition.playing_synth());
  cv_reader.set_smooth_pitch(settings.FeatureValue(FEATURE_PITCH_LAW));
  processor.set_gentle_mix(settings.FeatureValue(FEATURE_MIX_LAW) == 1);
  processor.set_send_mix(settings.FeatureValue(FEATURE_MIX_LAW) == 2);
  processor.set_output_division(
      1 << settings.FeatureValue(FEATURE_OUTPUT_DIVISION));
  processor.set_reverb_on_grains(settings.FeatureValue(FEATURE_REVERB_INPUT));
  // 0, the default, is the 2021/2024 grain stealing; 1 is the 2026 source's.
  const bool legacy_stealing = !settings.FeatureValue(FEATURE_GRAIN_STEALING);
  processor.set_legacy_stealing(legacy_stealing);
  synth.set_legacy_stealing(legacy_stealing);
  processor.set_unity_feedback(settings.FeatureValue(FEATURE_UNITY_FEEDBACK));
  processor.set_delay_crossfade(
      settings.FeatureValue(FEATURE_DELAY_CROSSFADE));
  resonator_placement = settings.FeatureValue(FEATURE_RESONATOR);
  processor.set_resonator(resonator_placement);
  if (freshly_baked && !skip_factory_test) {
    factory_test.Start();
    ui.set_factory_test(true);
    normalization_detector.Init(2);
    transition.Start(48000, &FactoryTest::ProcessFn, false);
  } else {
#ifdef PROFILE_INTERRUPT
    DebugPin::Init();
#endif  // PROFILE_INTERRUPT
    ui.set_factory_test(false);
    ui.ShowStorageStatus();
    synth_mode_start_time = 0;
    synth_fade = false;
    synth_mode = true;
  }
  active_processor_mode = ui.processor_mode();
  const bool dedicated = DedicatedProcessor(active_processor_mode);
  processor.set_suspended(dedicated);
  background_buffer_backup.set_suspended(dedicated);
  ready = true;
  
  // A frozen buffer saved by the granular engine stays in flash.
  processor.set_spectral(ui.spectral());
  SetResonatorAvailable();
  oliverb_mode = false;
  oliverb_restore_pending = ui.processor_mode() == PROCESSOR_OLIVERB;
  bool was_frozen = ui.processor_mode() == PROCESSOR_GRANULAR &&
      background_buffer_backup.Load();
  if (was_frozen) {
    ui.set_freeze_button_state(was_frozen);
    ConfigureAndStartCodec(false, true);
  }
  boot_stage = BOOT_STAGE_RUNNING;
}

void MonitorStateChange() {
  ui.ObserveProcessor(
      ProcessorMode(active_processor_mode), transition.busy());
  if (transition.RetryCodec()) {
    return;
  }
  if (!oliverb_mode && !DedicatedProcessor(active_processor_mode)) {
    UpdateResonator();
  }
  seed_latch_mode = ui.seed_latch();
  seed_latch_enabled = seed_latch_mode != 0;
  gain_control.set_attenuation(settings.FeatureValue(FEATURE_ATTENUATION));
  gain_control.set_ceiling(ui.gain_ceiling());
  processor.set_time_scan(ui.time_scan());
  processor.set_seed_latch_fade(
      settings.FeatureValue(FEATURE_SEED_LATCH_FADE));
  // The page moves the resonator; it restarts from silence.
  const uint8_t placement = ui.resonator();
  if (placement != resonator_placement) {
    resonator_placement = placement;
    processor.set_resonator(resonator_placement);
    SetResonatorAvailable();
  }
  ui.set_delay_active(!oliverb_mode && processor.delay_active());
  if (settings.FeatureValue(FEATURE_PITCH_NOTCH) ||
      settings.FeatureValue(FEATURE_LIVE_ASSIGN)) {
    ui.set_modulation_indication(active_processor_mode == PROCESSOR_ABYSS
        ? !settings.FeatureValue(FEATURE_PITCH_LAW) &&
          Abyss::PitchOnNotch(AbyssPitchPosition()) : cv_reader.pitch_on_notch(),
        cv_reader.cv(CV_ADC_CHANNEL_ASSIGN));
  }
  // Oliverb suspends the recent-note history with the recording.
  if (!oliverb_mode) {
    RememberNote(ui.intervals_mode(), !synth_mode && !grain_voice_playing &&
        !normalization_detector.normalized(
            NORMALIZATION_DETECTOR_CHANNEL_PITCH_CV),
        cv_reader.cv(CV_ADC_CHANNEL_PITCH),
        -cv_reader.pot(POTS_ADC_CHANNEL_PITCH_AMOUNT),
        system_clock.milliseconds());
  }
  ui.set_no_input(normalization_detector.no_input());
  ui.set_synth_mode(synth_mode);
  plaits_synth.set_bank(settings.FeatureValue(FEATURE_PLAITS_BANK));
  rings_synth.set_polyphony(settings.rings_polyphony());
  const SynthEngine selected = EffectiveSynth(ui.synth(), playable_synths);
  // Nothing swaps into or out of the voice while Beads plays itself: such a
  // Synth change waits for the next entry.
  const bool held = grain_voice_playing || (synth_mode &&
      grain_voice_available && selected == SYNTH_PLAITS);
  const SynthEngine wanted = held ? transition.playing_synth() : selected;
  // A custom image can leave out the voice's model: the six voices play.
  // Without that model Plaits may not be playable either: go by the choice.
  ui.set_synth_fault(selected == SYNTH_SILENT || (ui.synth() == SYNTH_PLAITS &&
      !grain_voice_available &&
      settings.FeatureValue(FEATURE_GRAIN_VOICE)));
  // FREEZE pressed or gated since the last block holds a handoff before it
  // shows; the first codec start is no handoff.
  const bool hold = ui.should_ignore_state_change() ||
      (transition.codec_running() &&
      (ui.freeze_button_state() || freeze_input.Read()));
  // A settled zone or polyphony change reconfigures Rings off the interrupt,
  // also while FREEZE sustains it.
  if (synth_mode && transition.codec_running() &&
      transition.playing_synth() == SYNTH_RINGS &&
      wanted == transition.playing_synth() &&
      rings_synth.configure_pending() && !transition.blanking() &&
      !ui.calibrating_or_testing()) {
    // FREEZE still drops what the state-change guard below drops.
    if (hold) {
      synth_mode_start_time = 0;
      ui.ClearSelfPlayRequest();
    }
    if (transition.Fade()) {
      SwapPaused(SYNTH_SILENT, transition.playing_synth());
    }
    return;
  }
  const uint8_t reverb_character = ui.reverb_character();
  const uint8_t playing_character = transition.reverb_character();
  if (!oliverb_mode && !DedicatedProcessor(active_processor_mode) &&
      !factory_test.running() && !ui.calibrating_or_testing() &&
      !transition.blanking() && reverb_character != playing_character &&
      (reverb_character > REVERB_CLOUDS || playing_character > REVERB_CLOUDS)) {
    if (hold) {
      ui.ClearSelfPlayRequest();
      synth_fade = false;
      synth_mode_start_time = 0;
    }
    if (transition.Fade()) {
      transition.Pause();
      transition.SetReverbCharacter(reverb_character, &processor, &synth);
      transition.Resume(AudioCallback(synth_mode));
    }
    return;
  }
  if (hold || transition.blanking()) {
    synth_fade = false;
    synth_mode_start_time = 0;
    ui.ClearSelfPlayRequest();
    transition.Cancel();
    return;
  }

  const ProcessorMode wanted_processor = ui.processor_mode();
  const bool wants_oliverb = wanted_processor == PROCESSOR_OLIVERB;
  if (wants_oliverb ||
      (oliverb_mode && !DedicatedProcessor(wanted_processor))) {
    const Processor::Media media = Processor::Media(settings.state().media);
    if (oliverb_mode == wants_oliverb && media == oliverb_media) {
      transition.Cancel();
      return;
    }
    // Oliverb plays on at 32 kHz; the quality only sets input clipping.
    if (oliverb_mode && wants_oliverb) {
      oliverb_media = media;
      gain_control.set_soft_clipping_mode(SoftClipping(media));
      transition.Cancel();
      return;
    }
    if (!transition.Fade()) {
      return;
    }

    transition.Pause();
    transition.EndClockTracking();
    oliverb_mode = wants_oliverb;
    if (oliverb_mode) {
      if (background_buffer_backup.saving()) {
        background_buffer_backup.Process(false);
      }
      if (DedicatedProcessor(active_processor_mode)) {
        processor.Configure(media, normalization_detector.mono());
        oliverb_restore_pending = true;
      }
      // The voice's tape does not stay under Oliverb.
      if (grain_voice_playing) {
        processor.Configure(media, normalization_detector.mono());
      }
      active_processor_mode = PROCESSOR_OLIVERB;
      oliverb_media = media;
      oliverb.Init(reverb_buffer);
      oliverb_limiter.Init(
          1.0f / (float(kOliverbSampleRate) * kReverbLimiterRelease),
          kReverbLimiterThreshold);
    } else {
      active_processor_mode = wanted_processor;
      const bool resume_mono = normalization_detector.mono();
      // A compatible suspended recording stays in its delay bank.
      const bool reset = processor.spectral() != ui.spectral() ||
          processor.media() != media || processor.mono() != resume_mono ||
          transition.bank_owner() != SYNTH_SILENT;
      if (reset) {
        processor.set_spectral(ui.spectral());
        background_buffer_backup.Restart();
        processor.Configure(media, resume_mono);
      }
      if (!ui.spectral() && (reset || oliverb_restore_pending) &&
          background_buffer_backup.Load()) {
        settings.mutable_state()->media = processor.media();
        ui.set_freeze_button_state(true);
      }
      oliverb_restore_pending = false;
      processor.ClearReverb();
      // FREEZE holds this change, so a paused frozen reverb was fading
      // out: end it.
      processor.EndFreezeFade();
    }
    SetResonatorAvailable();
    ConfigureAndStartCodec(false, true);
    return;
  }

  // Fade live synth changes before switching the render path.
  if (wanted != transition.playing_synth()) {
    const SynthEngine owner = wanted == SYNTH_RINGS || wanted == SYNTH_PLAITS
        ? wanted : transition.bank_owner();
    if (synth_mode && transition.codec_running()) {
      if (!transition.Fade()) {
        return;
      }
      SwapPaused(owner, wanted);
      return;
    }
    transition.set_playing_synth(wanted);
    ui.set_playing_synth(wanted);
  }

  // Once faded out, swap the engine. This clears the recording; a frozen
  // buffer saved to flash returns with the granular engine.
  if (wanted_processor != active_processor_mode &&
      (DedicatedProcessor(wanted_processor) || transition.faded_out())) {
    if (DedicatedProcessor(wanted_processor) && !transition.Fade()) {
      return;
    }
    transition.Pause();
    oliverb_mode = false;
    active_processor_mode = wanted_processor;
    if (DedicatedProcessor(active_processor_mode) &&
        background_buffer_backup.saving()) {
      background_buffer_backup.Process(false);
    }
    processor.set_spectral(active_processor_mode == PROCESSOR_SPECTRAL);
    SetResonatorAvailable();
    if (active_processor_mode != PROCESSOR_GRANULAR) {
      background_buffer_backup.Restart();
    }
    processor.Configure(Processor::Media(settings.state().media),
        normalization_detector.mono());
    const bool self_playing = synth_mode || grain_voice_playing;
    if (self_playing && settings.FeatureValue(FEATURE_SYNTH_TAIL)) {
      processor.ClearReverb();
    }
    if (active_processor_mode == PROCESSOR_GRANULAR &&
        background_buffer_backup.Load()) {
      // The restored recording keeps the quality it was saved with.
      settings.mutable_state()->media = processor.media();
      ui.set_freeze_button_state(true);
    }
    ConfigureAndStartCodec(false, self_playing);
    return;
  }
  
  // Manual self-play leaves the granular engine running until requested.
  const bool granular_no_input = normalization_detector.no_input() &&
      active_processor_mode == PROCESSOR_GRANULAR;
  const bool manual_self_play = settings.self_play_on_request();
  const bool self_playing = synth_mode || grain_voice_playing;
  if (granular_no_input &&
      (!manual_self_play || self_playing || ui.self_play_requested())) {
    if (manual_self_play) {
      synth_fade = false;
      // Self-play starts and stops only on a MEDIA hold.
      if (ui.self_play_requested()) {
        if (!transition.Fade()) {
          return;
        }
        ui.ClearSelfPlayRequest();
        transition.Pause();
        if (self_playing) {
          processor.Configure(Processor::Media(settings.state().media),
              normalization_detector.mono());
          if (settings.FeatureValue(FEATURE_SYNTH_TAIL)) {
            processor.ClearReverb();
          }
          ConfigureAndStartCodec(false, true);
        } else {
          StartSelfPlay(GrainVoiceWanted());
        }
      }
    } else if (!self_playing) {
      const uint32_t now = system_clock.milliseconds();
      const int start = synth_mode_start_time;
      if (synth_fade || (start && now - start >= 10000)) {
        // Finish the fade even if the callback resets the idle timer.
        synth_fade = true;
        if (!transition.Fade()) {
          return;
        }
        transition.Pause();
        StartSelfPlay(GrainVoiceWanted());
      } else if (!start) {
        synth_mode_start_time = now ? now : 1;
      }
    }
  } else {
    synth_fade = false;
    // Awful block of code to troubleshoot glitches related to changes of
    // sample rate and more general codec settings.
    //
    // static uint32_t elapsed = 0;
    // bool autoreset = (system_clock.milliseconds() - elapsed) >= 400;
    // if (autoreset) {
    //   settings.mutable_state()->media = 
    //       (settings.mutable_state()->media + 1) % 4;
    // }

    Processor::Media media = Processor::Media(settings.state().media);
    bool mono = granular_no_input ? processor.mono()
        : normalization_detector.mono();
    bool media_changed = media != processor.media();
    bool mono_changed = !DedicatedProcessor(active_processor_mode) &&
        mono != processor.mono();
    
    if (self_playing || mono_changed || media_changed) {
      if (!transition.Fade()) {
        return;
      }
      // elapsed = system_clock.milliseconds();
      transition.Pause();
      processor.Configure(media, mono);
      if (self_playing && settings.FeatureValue(FEATURE_SYNTH_TAIL)) {
        processor.ClearReverb();
      }
      ConfigureAndStartCodec(false, mono_changed || self_playing);
    }
    synth_mode_start_time = 0;
    ui.ClearSelfPlayRequest();
  }
  // Restarted, or nothing to restart after all: fade back in.
  transition.Cancel();
}

int main(void) {
  Init();

  while (1) {
    ui.DoEvents();
    factory_test.DoEvents();
    MonitorStateChange();
    if (!synth_mode && !processor.spectral()) {
      background_buffer_backup.Process(ui.freeze_led_state());
    } else if (!ui.freeze_led_state()) {
      background_buffer_backup.RetryThaw();
    }
    processor.Buffer();
    processor.WasteCPUCycles(16);
  }
}


#endif  // BEADS_EXTENDED_AUDIO
