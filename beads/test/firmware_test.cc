// Copyright 2026 Insolent Construct.
//
// Author: Insolent Construct (insolentconstruct@gmail.com)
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
//
// -----------------------------------------------------------------------------
//
// The firmware entry point, driven by host hardware.

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <new>
#include <sys/mman.h>

#include "stmlib/system/system_clock.h"

#include "beads/test/test_checker.h"

#define private public
#define protected public
#include "beads/background_buffer_backup.h"
#include "beads/blob/synth_choice.h"
#include "beads/calibrator.h"
#include "beads/cv_reader.h"
#include "beads/dsp/grain_voice.h"
#include "beads/dsp/fx/abyss.h"
#include "beads/dsp/plaits_synth.h"
#include "beads/dsp/rings_synth.h"
#include "beads/dsp/processor.h"
#include "beads/dsp/resonestor.h"
#include "beads/dsp/synth.h"
#include "beads/engine_transition.h"
#include "beads/factory_test.h"
#include "beads/gain_control.h"
#include "beads/ui.h"
#undef protected
#undef private

#define BEADS_TEST_CV_SHIMS
#include "beads/test/firmware_shims.h"

using namespace beads;
using namespace stmlib;

bool test_down[4];
uint32_t test_writes;
namespace beads {
bool test_probe;
bool test_freeze_input;
bool test_seed_input;
uint16_t CvAdc::values_[CV_ADC_CHANNEL_LAST];
bool CvAdc::calibrated_ = true;
uint16_t PotsAdc::values_[POTS_ADC_CHANNEL_LAST];
}  // namespace beads

extern EngineTransition transition;
SynthEngine& playing_synth = transition.playing_synth_;
SynthEngine& bank_owner = transition.bank_owner_;
int& codec_transition_frames = transition.codec_transition_frames_;
volatile bool& codec_fade = transition.codec_fade_;
float& reverb_style_gain = transition.reverb_style_gain_;
bool& clouds_style = transition.clouds_style_;

extern BackgroundBufferBackup background_buffer_backup;
extern Calibrator calibrator;
extern CvReader cv_reader;
extern Codec codec;
extern FactoryTest factory_test;
extern GainControl gain_control;
extern NormalizationDetector normalization_detector;
extern PlaitsSynth plaits_synth;
extern RingsSynth rings_synth;
extern uint8_t playable_synths;
extern SynthEngine& playing_synth;
extern SynthEngine& bank_owner;
// The Rings stand-in's calls, and whether Process is running.
bool in_audio;
uint32_t configure_calls;
uint32_t render_calls;
uint32_t configure_in_audio;
extern Processor processor;
extern Settings settings;
extern Synth synth;
extern Ui ui;
extern bool synth_mode;
extern int synth_mode_start_time;
extern int& codec_transition_frames;
extern volatile bool ready;
extern GateFlags previous_seed;
extern uint8_t seed_latch_mode;
void Init();
void MonitorStateChange();
void ConfigureAndStartCodec(bool new_synth_mode, bool reset_gain_control,
    bool new_grain_voice);
void SwapPaused(SynthEngine owner, SynthEngine playing);
void Process(const Codec::Event*, const Codec::Frame*, Codec::Frame*, size_t);
void ProcessGrainVoice(
    const Codec::Event*, const Codec::Frame*, Codec::Frame*, size_t);
extern GrainVoice grain_voice;
extern bool grain_voice_playing;
void StartSelfPlay(bool voice);
extern bool grain_voice_available;
extern "C" void SysTick_Handler();

// Only the cache warming/timing call WasteCPUCycles is skipped.
struct Rig;
Rig* current_rig = NULL;
void RigBlock(Rig* r);

void MainLoopStep() {
  ui.DoEvents();
  factory_test.DoEvents();
  MonitorStateChange();
  if (!synth_mode && !processor.spectral()) {
    background_buffer_backup.Process(ui.freeze_led_state());
  } else if (!ui.freeze_led_state()) {
    background_buffer_backup.RetryThaw();
  }
  processor.Buffer();
}

// One main loop pass; the audio interrupt runs on while main waits for a
// fade before a codec restart (#53).
void RunMainLoop() {
  extern volatile bool& codec_fade;
  extern float& reverb_style_gain;
  MainLoopStep();
  for (int i = 0; i < 64 && current_rig && codec_fade &&
       reverb_style_gain > 0.0f && codec.callback_; ++i) {
    RigBlock(current_rig);
  }
  if (codec_fade && reverb_style_gain == 0.0f) {
    MainLoopStep();
  }
}

template<typename T>
void PowerOnObject(T* object) {
  object->~T();
  memset(static_cast<void*>(object), 0, sizeof(T));
  new (object) T;
}

struct Rig {
  bool left;
  bool right;
  bool seed_patched;
  bool cv_patched[CV_ADC_CHANNEL_LAST];
  uint16_t cv[CV_ADC_CHANNEL_LAST];
  int32_t audio;
  Codec::Frame out[kMaxCodecBlockSize];
  std::vector<int32_t>* peaks;

  Rig(bool on_request, bool unpatched)
      : left(!unpatched), right(!unpatched), seed_patched(false), audio(0),
        peaks(NULL) {
    current_rig = this;
    TestFlashRepairAll();
    memset(reinterpret_cast<void*>(0x08100000), 255, 0x100000);
    PowerOnObject(&settings);
    settings.Init(false);
    settings.set_self_play_on_request(on_request);
    settings.SaveState();
    for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
      cv_patched[i] = false;
      cv[i] = 32768;
    }
    std::fill(PotsAdc::values_, PotsAdc::values_ + POTS_ADC_CHANNEL_LAST,
        32768);
    PotsAdc::values_[POTS_ADC_CHANNEL_FEEDBACK] = 0;
    PotsAdc::values_[POTS_ADC_CHANNEL_REVERB] = 0;
    PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 0;
    Reboot(false);
  }

  void Reboot(bool seed, bool freeze = false) {
    ready = false;
    PowerOnObject(&background_buffer_backup);
    PowerOnObject(&calibrator);
    PowerOnObject(&cv_reader);
    PowerOnObject(&codec);
    PowerOnObject(&factory_test);
    PowerOnObject(&gain_control);
    PowerOnObject(&normalization_detector);
    PowerOnObject(&plaits_synth);
    PowerOnObject(&processor);
    PowerOnObject(&settings);
    PowerOnObject(&synth);
    PowerOnObject(&ui);
    synth_mode = false;
    synth_mode_start_time = codec_transition_frames = 0;
    previous_seed = GATE_FLAG_LOW;
    std::fill(test_down, test_down + 4, false);
    test_down[SWITCH_SEED] = seed;
    test_down[SWITCH_FREEZE] = freeze;
    test_freeze_input = test_seed_input = false;
    Init();
    CHECK(codec.idle_stops_ == 0);
  }

  void Block() {
    Codec::Frame in[kMaxCodecBlockSize];
    Codec::Event events[kMaxCodecBlockSize];
    // The normalization probe reaches open jacks; patched signals replace it.
    for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
      CvAdc::values_[i] = cv_patched[i] ? cv[i] :
          (test_probe ? 16000 : 32768);
    }
    for (size_t i = 0; i < codec.block_size_; ++i) {
      in[i].l = left ? audio : (test_probe ? 1 : -1);
      in[i].r = right ? audio : (test_probe ? 1 : -1);
      events[i] = Codec::Event(
          ((seed_patched ? test_seed_input : test_probe)
              ? Codec::EVENT_SEED : 0)
          | (test_freeze_input ? Codec::EVENT_FREEZE : 0));
    }
    if (codec.callback_) {
      in_audio = true;
      codec.callback_(events, in, out, codec.block_size_);
      in_audio = false;
      if (peaks) {
        int32_t peak = 0;
        for (size_t i = 0; i < codec.block_size_; ++i) {
          // A clipped negative sample has no positive int32.
          peak = std::max(peak, std::abs(std::max(out[i].l, -INT32_MAX)));
        }
        peaks->push_back(peak);
      }
    }
  }

  void Tick(int milliseconds, bool main_loop) {
    while (milliseconds--) {
      // The first main step starts the codec; thereafter four callbacks/ms.
      if (main_loop) {
        RunMainLoop();
      }
      for (int i = 0; i < 4; ++i) {
        Block();
      }
      SysTick_Handler();
    }
  }

  // Clock-only waits are used after known silence, or when audio cannot affect
  // the decision. Boundary callbacks still verify the signal and gate state.
  void Advance(int milliseconds) {
    while (milliseconds--) {
      RunMainLoop();
      SysTick_Handler();
    }
  }

  void StartAutomatic() {
    Settle();
    Advance(10001);
    Settle();
  }

  void HoldMedia(bool consume) {
    test_down[SWITCH_MEDIA] = true;
    Tick(10, true);
    // The input and pots stay fixed during the hold; only the UI clock matters.
    Advance(1497);
    test_down[SWITCH_MEDIA] = false;
    // Dispatch the hold event, leaving MonitorStateChange to the caller.
    Tick(8, false);
    ui.DoEvents();
    if (consume) {
      RunMainLoop();
    }
  }

  // Eight 32 ms probe windows plus 250 ms of codec blanking.
  void Settle() {
    Tick(600, true);
    CHECK(codec.idle_stops_ == 0);
  }
};

void RigBlock(Rig* r) { r->Block(); }

void TestSynthFadeSurvivesTimerReset() {
  test_checker.Start("TestSynthFadeSurvivesTimerReset");
  extern volatile bool& codec_fade;
  extern float& reverb_style_gain;
  Rig r(false, true);
  r.left = false;
  r.Settle();
  CHECK(normalization_detector.no_input() && !synth_mode);
  synth_mode_start_time = system_clock.milliseconds();
  for (int i = 0; i < 10000; ++i) SysTick_Handler();
  reverb_style_gain = 1.0f;
  MonitorStateChange();
  CHECK(codec_fade && !synth_mode);
  synth_mode_start_time = 0;  // A late output peak in the callback.
  reverb_style_gain = 0.0f;
  MonitorStateChange();
  CHECK(synth_mode);
}

void FillAtSynthResume() {
  CHECK(playing_synth == SYNTH_BEADS && bank_owner == SYNTH_PLAITS);
  CHECK(ui.playing_synth_ == SYNTH_BEADS && !codec_fade);
  RigBlock(current_rig);
  CHECK(reverb_style_gain > 0.0f);
}

void TestSynthSwapResume() {
  test_checker.Start("TestSynthSwapResume");
  Rig r(false, false);
  r.audio = 0x20000000;
  r.Settle();
  SwapPaused(SYNTH_PLAITS, SYNTH_PLAITS);
  codec_fade = true;
  reverb_style_gain = transition.reverb_style_previous_gain_ = 0.0f;
  codec.on_resume_ = &FillAtSynthResume;
  SwapPaused(SYNTH_PLAITS, SYNTH_BEADS);
  codec.on_resume_ = NULL;
}

void TestSynthSwitchBeforeCodecStart() {
  test_checker.Start("TestSynthSwitchBeforeCodecStart");
  Rig r(false, false);
  CHECK(!codec.callback_ && synth_mode && bank_owner == SYNTH_SILENT);
  settings.set_synth(SYNTH_BEADS);
  ui.LoadOptions();
  playing_synth = SYNTH_PLAITS;
  MonitorStateChange();
  CHECK(playing_synth == SYNTH_BEADS);
  CHECK(codec.callback_ == &Process && !synth_mode);
  CHECK(bank_owner == SYNTH_SILENT);
}

// A live swap starts the new synth's reverb on an empty tank; the playing
// synth keeps its tail (#470).
void TestSynthSwapClearsReverb() {
  test_checker.Start("TestSynthSwapClearsReverb");
  extern uint16_t reverb_buffer[32768];
  Rig r(false, false);
  r.Settle();
  SwapPaused(SYNTH_PLAITS, SYNTH_BEADS);
  std::fill(&reverb_buffer[0], &reverb_buffer[32768], 0x1234);
  plaits_synth.reverb_.lp_1_ = 0.5f;
  SwapPaused(SYNTH_PLAITS, SYNTH_PLAITS);
  CHECK(std::count(&reverb_buffer[0], &reverb_buffer[32768], 0) == 32768);
  CHECK(plaits_synth.reverb_.lp_1_ == 0.0f);
  std::fill(&reverb_buffer[0], &reverb_buffer[32768], 0x1234);
  SwapPaused(SYNTH_PLAITS, SYNTH_PLAITS);
  CHECK(reverb_buffer[100] == 0x1234);
  synth.reverb_.lp_2_ = 0.5f;
  SwapPaused(SYNTH_PLAITS, SYNTH_BEADS);
  CHECK(reverb_buffer[100] == 0 && synth.reverb_.lp_2_ == 0.0f);
  r.Settle();
}

// A live synth swap or a change to or from synth mode leaves no engine
// tracking a SEED clock that may stop before it plays again; the playing
// synth keeps its clock through a bank change (#491).
void TestSynthSwapEndsClockTracking() {
  test_checker.Start("TestSynthSwapEndsClockTracking");
  extern void ConfigureAndStartCodec(bool new_synth_mode,
      bool reset_gain_control, bool new_grain_voice);
  Rig r(false, false);
  r.Settle();
  TriggerGenerator* generators[] = { &processor.trigger_generator_,
      &synth.trigger_generator_, &plaits_synth.trigger_generator_,
      &rings_synth.trigger_generator_ };
  SwapPaused(SYNTH_PLAITS, SYNTH_BEADS);
  for (int change = 0; change < 4; ++change) {
    for (int i = 0; i < 4; ++i) {
      generators[i]->audio_rate_ = generators[i]->accept_pulse_ = true;
    }
    if (change == 0) {
      SwapPaused(SYNTH_PLAITS, SYNTH_BEADS);
    } else if (change == 1) {
      SwapPaused(SYNTH_PLAITS, SYNTH_PLAITS);
    } else {
      ConfigureAndStartCodec(change == 2, true, false);
    }
    for (int i = 0; i < 4; ++i) {
      CHECK(generators[i]->audio_rate_ == (change == 0));
      CHECK(generators[i]->accept_pulse_ == (change == 0));
    }
  }
  r.Settle();
}

void TestSynthEntryCancelsBackup() {
  test_checker.Start("TestSynthEntryCancelsBackup");
  extern float& reverb_style_gain;
  Rig r(false, true);
  r.left = false;
  r.Settle();
  CHECK(normalization_detector.no_input() && !synth_mode);
  synth_mode_start_time = system_clock.milliseconds();
  for (int i = 0; i < 10000; ++i) SysTick_Handler();
  reverb_style_gain = 0.0f;
  background_buffer_backup.previous_freeze_state_ = true;
  background_buffer_backup.remaining_sectors_ = 1;
  MonitorStateChange();
  CHECK(synth_mode);
  CHECK(!background_buffer_backup.busy());
}

// The backup does not run in Oliverb, Abyss, Spectral or the synth. A FREEZE
// that rises as Granular returns waits the full delay, not one counted from
// before the pause.
void TestFreezeTimerAfterPause() {
  test_checker.Start("TestFreezeTimerAfterPause");
  extern uint8_t active_processor_mode;
  const ProcessorMode modes[] = { PROCESSOR_OLIVERB, PROCESSOR_ABYSS,
      PROCESSOR_SPECTRAL, PROCESSOR_GRANULAR };
  for (int i = 0; i < 4; ++i) {
    const bool synth_pause = modes[i] == PROCESSOR_GRANULAR;
    Rig r(false, synth_pause);
    r.Settle();
    if (synth_pause) {
      r.StartAutomatic();
      CHECK(synth_mode);
    } else {
      settings.SetFeatureValue(FEATURE_PROCESSOR, modes[i]);
      r.Settle();
      CHECK(active_processor_mode == modes[i]);
    }
    r.Advance(40000);
    if (synth_pause) {
      r.left = true;
    } else {
      settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_GRANULAR);
    }
    // Stop between the restart and the backup's turn in the same pass.
    for (int ms = 0; ms < 2000 &&
        (synth_mode || active_processor_mode != PROCESSOR_GRANULAR); ++ms) {
      r.Tick(1, false);
      MonitorStateChange();
    }
    CHECK(!synth_mode && active_processor_mode == PROCESSOR_GRANULAR);
    const uint32_t erases = TestFlashErases();
    test_freeze_input = true;
    r.Block();
    CHECK(ui.freeze_led_state());
    background_buffer_backup.Process(ui.freeze_led_state());
    CHECK(!background_buffer_backup.previous_freeze_state_);
    CHECK(TestFlashErases() == erases);

    // Held on, the save starts when the full delay has passed, not before.
    const uint32_t delay = background_buffer_backup.backup_delay_;
    for (uint32_t ms = 0; ms < delay - 100; ++ms) SysTick_Handler();
    background_buffer_backup.Process(ui.freeze_led_state());
    CHECK(!background_buffer_backup.previous_freeze_state_);
    CHECK(TestFlashErases() == erases);
    for (int ms = 0; ms < 100; ++ms) SysTick_Handler();
    background_buffer_backup.Process(ui.freeze_led_state());
    CHECK(background_buffer_backup.previous_freeze_state_);
    CHECK(TestFlashErases() > erases);
    test_freeze_input = false;
  }
}

void TestAutomaticSelfPlay() {
  test_checker.Start("TestAutomaticSelfPlay");
  Rig r(false, true);
  r.StartAutomatic();
  CHECK(synth_mode);
  r.left = true;
  r.Settle();
  CHECK(!synth_mode);
  r.left = false;
  r.Settle();
  // Silence: no grains or reverb tail from the initial synth.
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 32768;
  // Detection settles within a few hundred milliseconds.
  for (int i = 0; i < 2000 && !normalization_detector.no_input(); ++i) {
    r.Tick(1, true);
  }
  if (!CHECK(normalization_detector.no_input())) {
    return;
  }
  synth_mode_start_time = 0;
  RunMainLoop();
  const int start = synth_mode_start_time;
  r.Advance(9900);
  RunMainLoop();
  CHECK(!synth_mode);
  CHECK(synth_mode_start_time == start);
  r.Advance(101);
  CHECK(synth_mode);

  r.left = true;
  r.Settle();
  r.left = false;
  r.Settle();
  r.Advance(5000);
  CHECK(synth_mode_start_time != 0);
  test_freeze_input = true;
  r.Tick(1, true);
  RunMainLoop();
  CHECK(synth_mode_start_time == 0);
  test_freeze_input = false;
  r.Tick(2, true);
  r.Advance(9900);
  RunMainLoop();
  CHECK(!synth_mode);
  r.Advance(102);
  CHECK(synth_mode);

  r.left = r.right = true;
  r.audio = 0x20000000;
  r.Settle();
  // The callback resets the idle timer when actual OUT exceeds 0.01.
  synth_mode_start_time = 123;
  r.Block();
  CHECK(fabs(double(r.out[codec.block_size_ - 1].l)) > 21474836);
  CHECK(synth_mode_start_time == 0);

  Rig tail(false, false);
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 65535;
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 0;
  PotsAdc::values_[POTS_ADC_CHANNEL_SIZE] = 50000;
  PotsAdc::values_[POTS_ADC_CHANNEL_SHAPE] = 0;
  for (int i = 0; i < 3000; ++i) {
    tail.audio = i & 1 ? 0x20000000 : -0x20000000;
    tail.Tick(1, true);
  }
  tail.left = tail.right = false;
  tail.Tick(100, true);
  CHECK(normalization_detector.no_input());
  bool heard = false;
  for (int i = 0; i < 1200; ++i) {
    RunMainLoop();
    tail.Block();
    for (size_t j = 0; j < codec.block_size_; ++j) {
      if (fabs(double(tail.out[j].l)) > 21474836.0 ||
          fabs(double(tail.out[j].r)) > 21474836.0) {
        heard = true;
        CHECK(synth_mode_start_time == 0);
      }
    }
  }
  CHECK(heard);  // Audible grains delay self-play even with both jacks open.
}

void TestRequestedSelfPlay() {
  test_checker.Start("TestRequestedSelfPlay");
  Rig r(true, true);
  CHECK(codec.callback_ == NULL);  // No synth audio at power-on.
  r.Settle();
  CHECK(!synth_mode);
  r.Advance(11000);
  CHECK(!synth_mode);
  r.HoldMedia(false);
  CHECK(ui.self_play_requested());
  CHECK(!synth_mode);
  RunMainLoop();
  CHECK(synth_mode);
  CHECK(!ui.self_play_requested());
  r.Settle();
  r.HoldMedia(false);
  CHECK(synth_mode);
  RunMainLoop();
  CHECK(!synth_mode);
  r.Settle();
  r.left = true;
  r.audio = 0x10000000;
  r.Settle();
  settings.mutable_state()->gain = 20;
  r.HoldMedia(true);
  CHECK(!synth_mode);
  CHECK(settings.state().gain == 0);
  CHECK(gain_control.time_ == gain_control.ignore_time_);
}

void TestManualSelfPlayIdleQuality() {
  test_checker.Start("TestManualSelfPlayIdleQuality");
  Rig r(true, true);
  r.Settle();
  CHECK(!synth_mode && normalization_detector.no_input());
  CHECK(processor.media() == Processor::MEDIA_DIGITAL);

  test_freeze_input = true;
  r.Tick(1, true);
  test_down[SWITCH_MEDIA] = true;
  r.Tick(20, true);
  test_down[SWITCH_MEDIA] = false;
  r.Tick(20, true);
  CHECK(settings.state().media == Processor::MEDIA_VINTAGE_DIGITAL);
  CHECK(processor.media() == Processor::MEDIA_DIGITAL);

  const uint32_t writes = test_writes;
  test_freeze_input = false;
  r.Settle();
  r.Advance(11000);
  CHECK(normalization_detector.no_input());
  CHECK(!synth_mode);
  CHECK(processor.media() == Processor::MEDIA_VINTAGE_DIGITAL);
  CHECK(test_writes == writes);

  r.HoldMedia(true);
  r.Settle();
  CHECK(synth_mode && codec.sample_rate_ == 48000);
  const int restarts = codec.restarts_;
  test_down[SWITCH_MEDIA] = true;
  r.Tick(20, true);
  test_down[SWITCH_MEDIA] = false;
  r.Tick(20, true);
  r.Settle();
  CHECK(settings.state().media == Processor::MEDIA_CLEAN_TAPE);
  CHECK(processor.media() == Processor::MEDIA_VINTAGE_DIGITAL);
  CHECK(synth_mode && codec.sample_rate_ == 48000);
  CHECK(codec.restarts_ == restarts);

  r.HoldMedia(true);
  r.Settle();
  CHECK(!synth_mode && normalization_detector.no_input());
  CHECK(processor.media() == Processor::MEDIA_CLEAN_TAPE);
  CHECK(codec.sample_rate_ == int(processor.sample_rate()));
}

void TestSelfPlayRequestLifecycle() {
  test_checker.Start("TestSelfPlayRequestLifecycle");
  for (int blocker = 0; blocker < 5; ++blocker) {
    Rig r(true, true);
    r.Settle();
    r.HoldMedia(false);
    CHECK(ui.self_play_requested());
    if (blocker == 0) {
      test_freeze_input = true;
      r.Block();
    } else if (blocker == 1) {
      ui.mode_ = Ui::MODE_CALIBRATION_1;
    } else if (blocker == 2) {
      ui.set_factory_test(true);
    } else if (blocker == 3) {
      codec_transition_frames = 1;
    } else {
      r.left = true;
      // Settle detection without consuming the already raised request.
      r.Tick(350, false);
    }
    RunMainLoop();
    CHECK(!synth_mode);
    CHECK(!ui.self_play_requested());
    test_freeze_input = false;
    ui.mode_ = Ui::MODE_NORMAL;
    r.Settle();
    CHECK(!synth_mode);
  }
}

void TestMonoStereo() {
  test_checker.Start("TestMonoStereo");
  Rig r(false, false);
  r.Settle();
  CHECK(!processor.mono());
  r.right = false;
  r.Settle();
  CHECK(processor.mono());
  r.right = true;
  r.Settle();
  CHECK(!processor.mono());
  r.left = false;
  r.Settle();
  CHECK(processor.mono());
}

void TestFrozenQualityLock() {
  test_checker.Start("TestFrozenQualityLock");
  Rig r(false, false);
  r.Settle();
  CHECK(processor.media() == Processor::MEDIA_DIGITAL);
  test_freeze_input = true;
  r.Tick(1, true);
  test_down[SWITCH_MEDIA] = true;
  r.Tick(10, true);
  test_down[SWITCH_MEDIA] = false;
  r.Tick(10, true);
  CHECK(settings.state().media == Processor::MEDIA_VINTAGE_DIGITAL);
  r.right = false;
  r.Settle();
  CHECK(!processor.mono());
  CHECK(processor.media() == Processor::MEDIA_DIGITAL);
  test_freeze_input = false;
  r.Tick(2, true);
  r.Settle();
  CHECK(processor.mono());
  CHECK(processor.media() == Processor::MEDIA_VINTAGE_DIGITAL);
}

// The reserve fed to Ui here; its LED colours are checked in options_test.cc
// (TestOverwriteReserveDisplay). PWM output is driver code, not tested.
void TestOverwriteIndicator() {
  test_checker.Start("TestOverwriteIndicator");
  Rig r(false, false);
  r.Settle();
  test_freeze_input = true;
  r.Tick(1, true);
  test_freeze_input = false;
  r.Tick(1, true);
  // Observe the reserve before each callback (the callback feeds UI first).
  float minimum = 1.0f;
  bool passed = false;
  for (int i = 0; i < 17000; ++i) {
    const float expected = processor.overwrite_reserve();
    r.Block();
    CHECK(fabsf(ui.overwrite_reserve_ - expected) < 1.0e-6f);
    minimum = std::min(minimum, ui.overwrite_reserve_);
    if (minimum < 0.01f && ui.overwrite_reserve_ == 1.0f) {
      passed = true;
    }
  }
  CHECK(minimum < 0.01f);
  CHECK(passed);
  // Enter self-play with a low granular reserve, so the override is visible.
  settings.set_self_play_on_request(true);
  r.left = r.right = false;
  r.Settle();
  test_freeze_input = true;
  r.Tick(1, true);
  test_freeze_input = false;
  r.Tick(1, true);
  for (int i = 0; i < 15800; ++i) {
    r.Block();
  }
  r.HoldMedia(false);
  CHECK(processor.overwrite_reserve() < 0.5f);
  RunMainLoop();
  CHECK(synth_mode);
  r.Tick(260, true);
  r.Block();
  CHECK(processor.overwrite_reserve() < 0.5f);
  CHECK(ui.overwrite_reserve_ == 1.0f);
}

void TestTriggerOutput() {
  test_checker.Start("TestTriggerOutput");
  for (int mode = 0; mode < 2; ++mode) {
    Rig r(false, !mode);
    PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 0;
    r.audio = 0x10000000;
    r.Settle();
    if (!mode) {
      r.StartAutomatic();
    }
    settings.mutable_state()->gate_output_mode = 1;
    bool high = false;
    bool low = false;
    for (int j = 0; j < 800; ++j) {
      r.Block();
      for (size_t i = 0; i < codec.block_size_; ++i) {
        const int32_t gate = r.out[i].r;
        // Integer conversion of -0.8f is exact at this scale.
        CHECK(gate == 0 || gate == -1717986944);
        high |= gate < 0;
        low |= gate == 0;
      }
    }
    CHECK(high && low);
    settings.mutable_state()->gate_output_mode = 0;
    bool audio = false;
    for (int j = 0; j < 100; ++j) {
      r.Block();
      for (size_t i = 0; i < codec.block_size_; ++i) {
        audio |= r.out[i].r != 0 && r.out[i].r != -1717986944;
      }
    }
    CHECK(audio);
  }
}

void TestStartupBranches() {
  test_checker.Start("TestStartupBranches");
  Rig r(false, true);
  settings.mutable_persistent_data()->adc_calibration[0].offset = 0.987f;
  settings.SavePersistentData();
  settings.mutable_state()->media = 1;
  settings.mutable_state()->gain = 22;
  settings.SaveState();
  r.Reboot(true);
  CHECK(settings.state().media == 3 && settings.state().gain == 0);
  CHECK(settings.persistent_data().adc_calibration[0].offset == 0.987f);
  CHECK(!factory_test.running());
  // SEED read open by Ui::Init, down a moment later: one reading decides,
  // so no reset and no ignored press (#442).
  settings.mutable_state()->media = 1;
  settings.SaveState();
  TestGpioHighOnce() = SEED_SW_GPIO_PIN;
  r.Reboot(true);
  CHECK(TestGpioHighOnce() == -1);
  CHECK(settings.state().media == 1);
  CHECK(!ui.suppressed_press_[SWITCH_SEED]);
  // A new module's blank storage starts the factory test.
  memset(reinterpret_cast<void*>(0x08100000), 255, 0x100000);
  r.Reboot(false);
  CHECK(factory_test.running());
  CHECK(ui.mode_ == Ui::MODE_FACTORY_TEST);
  CHECK(codec.callback_ == &FactoryTest::ProcessFn);
  r.Tick(20, true);
  uint32_t writes = test_writes;
  r.Reboot(false);
  CHECK(!factory_test.running());
  CHECK(ui.mode_ == Ui::MODE_NORMAL);
  CHECK(test_writes == writes);
  // Break the persisted CALI header checksum, not the in-memory object:
  // damaged storage never starts the factory test.
  reinterpret_cast<uint8_t*>(0x081e0000)[6] ^= 1;
  reinterpret_cast<uint8_t*>(0x081c0000)[6] ^= 1;  // And its mirror.
  writes = test_writes;
  r.Reboot(false);
  CHECK(!factory_test.running());
  CHECK(settings.write_locked());
  CHECK(ui.mode_ == Ui::MODE_STORAGE_WARNING);
  CHECK(test_writes == writes);
  r.Settle();
  CHECK(codec.callback_ == &Process);
}

bool AllLeds(int intensity) {
  for (int i = 0; i < LED_LAST; ++i) {
    if (ui.leds_.intensity_[i] != intensity) {
      return false;
    }
  }
  return true;
}

// A module in use whose calibration and its mirror are both lost.
void LoseCalibration() {
  for (int i = 0; i < 4; ++i) {
    settings.mutable_state()->gain = uint8_t(10 + i);
    settings.SaveState();
  }
  TestFlashDamage(0x081e0000 + 32);
  TestFlashDamage(0x081c0000 + 32);
}

extern volatile uint8_t boot_stage;
void ShowFault();
TIM_TypeDef test_tim[3];
uint8_t stages_read = 0;
uint8_t staging_stages_read = 0;

// The stage of each masked read, by region: settings, the frozen buffer, or
// the staging area between them, which both read.
void RecordStage() {
  const uint32_t start = TestFlash().range_start;
  if (start >= 0x081c0000 - kStagingSize && start < 0x081c0000) {
    staging_stages_read |= 1 << boot_stage;
    return;
  }
  const bool settings_read = start >= 0x081c0000;
  stages_read |= 1 << (boot_stage + (settings_read ? 0 : 4));
}

// A startup fault shows red and one ASSIGN LED per completed stage.
// Failed ADC1 calibration holds every CV at 0 V.
void TestUncalibratedCvs() {
  test_checker.Start("TestUncalibratedCvs");
  Rig r(false, true);
  settings.mutable_persistent_data()->adc_calibration[
      CV_ADC_CHANNEL_PITCH].offset = 61.0f;
  settings.SavePersistentData();
  CvAdc::calibrated_ = false;
  r.Reboot(false);
  for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
    CvAdc::values_[i] = 0;
  }
  for (int i = 0; i < 100; ++i) {
    cv_reader.Read();
  }
  for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
    CHECK(cv_reader.cv(CvAdcChannel(i)) == 0.0f);
  }
  // The fine TIME CV option keeps the clamp.
  cv_reader.UseFineTimeCv(
      settings.persistent_data().adc_calibration[CV_ADC_CHANNEL_TIME]);
  for (int i = 0; i < 100; ++i) {
    cv_reader.Read();
  }
  CHECK(cv_reader.cv(CV_ADC_CHANNEL_TIME) == 0.0f);
  CvAdc::calibrated_ = true;
  r.Reboot(false);
  for (int i = 0; i < 100; ++i) {
    cv_reader.Read();
  }
  CHECK(cv_reader.cv(CV_ADC_CHANNEL_PITCH) > 1.0f);
}

// A cue starting on the clock's zero tick shows for its full length.
void TestCueAtTickZero() {
  test_checker.Start("TestCueAtTickZero");
  Rig r(false, true);
  r.Settle();
  system_clock.Init();
  ui.gestures_.WarnProcessor();
  ui.FlashOptionsPage(0);
  ui.set_delay_active(!ui.delay_active_);
  // The stale cue pass in the same millisecond leaves them current.
  ui.cue_age_time_ = -1000;
  ui.DoEvents();
  CHECK(ui.gestures_.cue_active() && ui.options_flash_active_);
  CHECK(ui.delay_cue_active_);
  CHECK(!ui.gestures_.cue_time() && !ui.options_flash_time_);
  CHECK(!ui.delay_cue_time_);
  // The options page flash lights its knobs for 100 ms, to the last one.
  r.Tick(1, true);
  CHECK(ui.leds_.intensity_[LED_MEDIA_R] == 255);  // The refusal.
  CHECK(!ui.leds_.intensity_[LED_MEDIA_G]);
  r.Tick(98, true);
  CHECK(system_clock.milliseconds() == 99);
  int lit = 0, pages = 0;
  for (int i = 0; i < MIX_PARAMETER_LAST; ++i) {
    if (kOptionPages[0].leds & (1 << i)) {
      ++pages;
      lit += ui.leds_.intensity_[LED_ASSIGN_1 + i] == 255;
    }
  }
  CHECK(pages && lit == pages);
  r.Tick(1, true);
  lit = 0;
  for (int i = 0; i < MIX_PARAMETER_LAST; ++i) {
    lit += (kOptionPages[0].leds & (1 << i)) &&
        ui.leds_.intensity_[LED_ASSIGN_1 + i] == 255;
  }
  CHECK(lit < pages);
  // The delay cue alone, on the zero tick: red for 150 ms.
  settings.SetFeatureValue(FEATURE_DELAY_CUE, 1);
  ui.gestures_.cue_active_ = false;
  system_clock.Init();
  ui.set_delay_active(!ui.delay_active_);
  r.Tick(149, false);
  CHECK(ui.leds_.intensity_[LED_MEDIA_R] == 255 &&
        !ui.leds_.intensity_[LED_MEDIA_G]);
  r.Tick(1, false);
  CHECK(ui.leds_.intensity_[LED_MEDIA_R] != 255 ||
        ui.leds_.intensity_[LED_MEDIA_G]);
}

void TestFaultCue() {
  test_checker.Start("TestFaultCue");
  Rig r(false, true);
  boot_stage = 0;
  r.Reboot(false);
  CHECK(boot_stage == 3);
  LoseCalibration();
  boot_stage = 0;
  r.Reboot(false);
  CHECK(boot_stage == 3);
  // SEED repair scans the frozen buffer's sectors in their own stage.
  TestFlashDamage(0x08100000 + 32);
  boot_stage = 0;
  stages_read = staging_stages_read = 0;
  TestFlash().on_read = &RecordStage;
  r.Reboot(true);
  TestFlash().on_read = NULL;
  CHECK(boot_stage == 3);
  CHECK((stages_read & 0x0f) == (1 << 1));
  CHECK((stages_read >> 4) == (1 << 2));
  CHECK(staging_stages_read == ((1 << 1) | (1 << 2)));
  for (int stage = 0; stage < 4; ++stage) {
    boot_stage = stage;
    // The updater's hand-off: every compare at 0, the quality LED white.
    for (int i = 0; i < 3; ++i) {
      test_tim[i].CCR1 = test_tim[i].CCR2 = test_tim[i].CCR3 = 0;
      test_tim[i].CCR4 = 0;
    }
    TIM3->CCR2 = 255;
    ShowFault();
    CHECK(TIM1->CCR1 == 0);
    CHECK(TIM1->CCR2 == 255);
    CHECK(TIM1->CCR3 == 255);
    CHECK(TIM3->CCR1 == 0 && TIM3->CCR2 == 0 && TIM3->CCR3 == 0);
    CHECK(TIM4->CCR2 == (stage > 0 ? 191u : 0u));
    CHECK(TIM4->CCR3 == (stage > 1 ? 191u : 0u));
    CHECK(TIM4->CCR4 == (stage > 2 ? 191u : 0u));
  }
  boot_stage = 3;
}

void TestSuppressedStorageChord() {
  test_checker.Start("TestSuppressedStorageChord");
  Rig r(false, true);
  LoseCalibration();
  r.Reboot(false);
  test_down[SWITCH_ASSIGN] = true;
  r.Tick(3010, true);
  CHECK(ui.mode_ == Ui::MODE_NORMAL);
  test_down[SWITCH_FREEZE] = true;
  r.Tick(20, true);
  CHECK(ui.freeze_button_state_);
  CHECK(!settings.state().disable_autosave);
}

void TestWarningChordDebounceBoundary() {
  test_checker.Start("TestWarningChordDebounceBoundary");
  Rig r(false, true);
  LoseCalibration();
  r.Reboot(false);
  while (system_clock.milliseconds() - ui.storage_status_time_ < 2998) {
    r.Advance(1);
  }
  CHECK(ui.mode_ == Ui::MODE_STORAGE_WARNING);
  test_down[SWITCH_ASSIGN] = true;
  r.Tick(20, true);
  CHECK(ui.mode_ == Ui::MODE_NORMAL);
  test_down[SWITCH_FREEZE] = true;
  r.Tick(20, true);
  CHECK(ui.freeze_button_state_);
  CHECK(!settings.state().disable_autosave);
}

void TestWarningQuickRepress() {
  test_checker.Start("TestWarningQuickRepress");
  Rig r(false, true);
  LoseCalibration();
  r.Reboot(false);
  test_down[SWITCH_FREEZE] = true;
  r.Advance(3010);
  CHECK(ui.mode_ == Ui::MODE_NORMAL);
  CHECK(!ui.freeze_button_state_);
  test_down[SWITCH_FREEZE] = false;
  r.Advance(7);
  CHECK(ui.switches_.released(SWITCH_FREEZE));
  test_down[SWITCH_FREEZE] = true;
  r.Advance(20);
  CHECK(ui.freeze_button_state_);
}

void TestWarningBounceBetweenReads() {
  test_checker.Start("TestWarningBounceBetweenReads");
  Rig r(false, true);
  LoseCalibration();
  r.Reboot(false);
  while (system_clock.milliseconds() - ui.storage_status_time_ < 2999) {
    r.Advance(1);
  }
  CHECK(ui.mode_ == Ui::MODE_STORAGE_WARNING);
  // Sample low for debounce and high for the immediate read.
  TestGpioLowOnce() = FREEZE_SW_GPIO_PIN;
  r.Advance(1);
  CHECK(TestGpioLowOnce() == -1);
  test_down[SWITCH_FREEZE] = true;
  r.Advance(20);
  CHECK(ui.mode_ == Ui::MODE_NORMAL);
  CHECK(!ui.freeze_button_state_);
}

void TestWarningReleaseOnLastPoll() {
  test_checker.Start("TestWarningReleaseOnLastPoll");
  Rig r(false, true);
  LoseCalibration();
  r.Reboot(false);
  test_down[SWITCH_FREEZE] = true;
  while (system_clock.milliseconds() - ui.storage_status_time_ < 2993) {
    r.Advance(1);
  }
  test_down[SWITCH_FREEZE] = false;
  r.Advance(6);
  CHECK(ui.mode_ == Ui::MODE_STORAGE_WARNING);
  // The seventh high sample lands on the last warning poll.
  r.Advance(1);
  CHECK(ui.switches_.released(SWITCH_FREEZE));
  test_down[SWITCH_FREEZE] = true;
  r.Advance(20);
  CHECK(ui.mode_ == Ui::MODE_NORMAL);
  CHECK(ui.freeze_button_state_);
}

void TestWarningRepressOnFirstPoll() {
  test_checker.Start("TestWarningRepressOnFirstPoll");
  Rig r(false, true);
  LoseCalibration();
  r.Reboot(false);
  test_down[SWITCH_FREEZE] = true;
  while (system_clock.milliseconds() - ui.storage_status_time_ < 2994) {
    r.Advance(1);
  }
  test_down[SWITCH_FREEZE] = false;
  r.Advance(6);
  // The seventh high sample lands on the first normal poll, pressed again.
  test_down[SWITCH_FREEZE] = true;
  TestGpioHighOnce() = FREEZE_SW_GPIO_PIN;
  r.Advance(1);
  CHECK(ui.switches_.released(SWITCH_FREEZE));
  r.Advance(20);
  CHECK(ui.mode_ == Ui::MODE_NORMAL);
  CHECK(ui.freeze_button_state_);
}

void TestWarningHighThenLowRead() {
  test_checker.Start("TestWarningHighThenLowRead");
  Rig r(false, true);
  LoseCalibration();
  r.Reboot(false);
  while (system_clock.milliseconds() - ui.storage_status_time_ < 2999) {
    r.Advance(1);
  }
  CHECK(ui.mode_ == Ui::MODE_STORAGE_WARNING);
  // Sample high for debounce and low for the immediate read.
  test_down[SWITCH_FREEZE] = true;
  TestGpioHighOnce() = FREEZE_SW_GPIO_PIN;
  r.Advance(1);
  CHECK(TestGpioHighOnce() == -1);
  r.Advance(20);
  CHECK(ui.mode_ == Ui::MODE_NORMAL);
  CHECK(!ui.freeze_button_state_);
}

void TestStorageWarning() {
  test_checker.Start("TestStorageWarning");
  Rig r(false, true);
  settings.mutable_persistent_data()->adc_calibration[0].offset = 0.987f;
  settings.SavePersistentData();
  LoseCalibration();
  static uint8_t sector[0x20000];
  memcpy(sector, reinterpret_cast<void*>(0x081e0000), sizeof(sector));
  const uint32_t writes = test_writes;
  for (int boot = 0; boot < 2; ++boot) {
    r.Reboot(false);
    CHECK(settings.write_locked());
    CHECK(!factory_test.running());
    CHECK(settings.persistent_data().adc_calibration[0].offset != 0.987f);
    CHECK(settings.state().gain == 0);
    // At every power-up, all LEDs blink fast for 3 s, as MODE_PANIC does,
    // and buttons held through it do nothing.
    CHECK(ui.mode_ == Ui::MODE_STORAGE_WARNING);
    test_down[SWITCH_ASSIGN] = true;
    test_down[SWITCH_MEDIA] = true;
    bool lit = false;
    bool dark = false;
    for (int i = 0; i < 2990; ++i) {
      r.Tick(1, true);
      lit = lit || AllLeds(255);
      dark = dark || AllLeds(0);
    }
    CHECK(lit && dark);
    CHECK(ui.mode_ == Ui::MODE_STORAGE_WARNING);
    r.Tick(20, true);
    CHECK(ui.mode_ == Ui::MODE_NORMAL);
    r.Tick(2000, true);
    test_down[SWITCH_ASSIGN] = false;
    test_down[SWITCH_MEDIA] = false;
    r.Tick(100, true);
    CHECK(ui.mode_ == Ui::MODE_NORMAL);
    CHECK(!ui.options_.active());
    CHECK(settings.state().assignable_cv_destination == 0);
    CHECK(settings.state().media == 3);
    // Then normal play; changes apply in RAM and nothing is written.
    test_down[SWITCH_MEDIA] = true;
    r.Tick(50, true);
    test_down[SWITCH_MEDIA] = false;
    r.Tick(50, true);
    CHECK(settings.state().media == 2);
    CHECK(test_writes == writes);
    TestFlashExpose(true);
    CHECK(!memcmp(sector, reinterpret_cast<void*>(0x081e0000),
        sizeof(sector)));
  }
}

void TestStorageRepair() {
  test_checker.Start("TestStorageRepair");
  // A torn calibration with its mirror intact: restored without a word,
  // and no repair touches the frozen buffer.
  {
    Rig r(false, true);
    settings.mutable_persistent_data()->adc_calibration[0].offset = 0.987f;
    settings.SavePersistentData();
    TestFlashDamage(0x081e0000 + 32);
    TestFlashDamage(0x08100000 + 0x30000);
    r.Reboot(false);
    CHECK(!settings.write_locked());
    CHECK(ui.mode_ == Ui::MODE_NORMAL);
    CHECK(settings.persistent_data().adc_calibration[0].offset == 0.987f);
    CHECK(TestFlash().num_damaged == 1);
  }
  // Repaired with the factory calibration: the green mode LED blinks for
  // 3 s with the three ASSIGN LEDs lit, and the frozen buffer is erased.
  {
    Rig r(false, true);
    LoseCalibration();
    TestFlashDamage(0x08100000 + 0x30000);
    r.Reboot(true);
    CHECK(settings.repair() == STORAGE_REPAIR_CALIBRATION_RESET);
    CHECK(!settings.write_locked());
    CHECK(TestFlash().num_damaged == 0);
    CHECK(ui.mode_ == Ui::MODE_REPAIR_CALIBRATION_RESET);
    r.Tick(100, true);
    CHECK(ui.leds_.intensity_[LED_MEDIA_G] == 255);
    CHECK(ui.leds_.intensity_[LED_MEDIA_R] == 0);
    CHECK(ui.leds_.intensity_[LED_ASSIGN_1] == 255);
    CHECK(ui.leds_.intensity_[LED_ASSIGN_2] == 255);
    CHECK(ui.leds_.intensity_[LED_ASSIGN_3] == 255);
    r.Tick(500, true);
    CHECK(ui.leds_.intensity_[LED_MEDIA_G] == 0);
    r.Tick(2420, true);
    CHECK(ui.mode_ == Ui::MODE_NORMAL);
    test_down[SWITCH_SEED] = false;
    r.Reboot(false);
    CHECK(ui.mode_ == Ui::MODE_NORMAL);
    CHECK(!settings.write_locked());
  }
  // Failed: red mode LED and ASSIGN LEDs blinking; still guarded, and the
  // frozen buffer is left alone.
  {
    Rig r(false, true);
    LoseCalibration();
    TestFlashDamage(0x08100000 + 0x30000);
    TestFlashFailures() = 1000;
    r.Reboot(true);
    TestFlashFailures() = 0;
    CHECK(settings.repair() == STORAGE_REPAIR_FAILED);
    CHECK(settings.write_locked());
    CHECK(TestFlash().num_damaged == 3);
    CHECK(ui.mode_ == Ui::MODE_REPAIR_FAILED);
    r.Tick(50, true);
    CHECK(ui.leds_.intensity_[LED_MEDIA_R] == 255);
    CHECK(ui.leds_.intensity_[LED_MEDIA_G] == 0);
    CHECK(ui.leds_.intensity_[LED_ASSIGN_2] == 255);
    r.Tick(100, true);
    CHECK(ui.leds_.intensity_[LED_MEDIA_R] == 0);
    CHECK(ui.leds_.intensity_[LED_ASSIGN_2] == 0);
    r.Tick(2900, true);
    CHECK(ui.mode_ == Ui::MODE_NORMAL);
    test_down[SWITCH_SEED] = false;
    r.Reboot(false);
    CHECK(ui.mode_ == Ui::MODE_STORAGE_WARNING);
    // The lock holds for the frozen buffer's erase too.
    background_buffer_backup.EraseDamagedSectors();
    CHECK(TestFlash().num_damaged == 3);
    TestFlashRepairAll();
  }
}

// Independent DSP invocation: the expected Parameters route one ADC channel
// each. Comparing full rendered samples catches both missing and cross routing.
void TestCallbackCvRouting() {
  test_checker.Start("TestCallbackCvRouting");
  static Processor expected;
  static uint8_t memory_1[512 * 1024];
  static uint8_t memory_2[256 * 1024];
  static uint16_t reverb[32768];
  extern uint8_t delay_buffer_1[];
  extern uint8_t delay_buffer_2[];
  extern uint16_t reverb_buffer[];
  for (int channel = 0; channel <= CV_ADC_CHANNEL_LAST; ++channel) {
    const bool width = channel == CV_ADC_CHANNEL_LAST;
    Rig r(false, false);
    if (width) {
      settings.set_stereo_width(128);
      settings.set_width_assigned(true);
      settings.set_delay_mode(DELAY_MODE_WIDE_DETENT);
    }
    for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
      r.cv_patched[i] = true;
    }
    // Every channel starts at zero; one channel alone then receives a step.
    for (int i = POTS_ADC_CHANNEL_TIME_AMOUNT;
         i <= POTS_ADC_CHANNEL_PITCH_AMOUNT; ++i) {
      PotsAdc::values_[i] = 65535;
    }
    PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 0;
    PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 40000;
    r.Settle();
    uint8_t* buffers[] = { delay_buffer_1, delay_buffer_1 + 256 * 1024,
        delay_buffer_2 };
    uint8_t* reference[] = { memory_1, memory_1 + 256 * 1024, memory_2 };
    PowerOnObject(&processor);
    PowerOnObject(&expected);
    processor.Init(buffers, reverb_buffer);
    expected.Init(reference, reverb);
    // Identical, non-silent recording makes TIME/SIZE/SHAPE observable.
    for (size_t i = 0; i < kDelayBufferSizeBits / 8; ++i) {
      const uint8_t sample = uint8_t(i * 37 + i / 256);
      *processor.delay_buffer_raw_bytes(i) = sample;
      *expected.delay_buffer_raw_bytes(i) = sample;
    }
    r.cv[width ? CV_ADC_CHANNEL_ASSIGN : channel] = 30000;
    bool nonzero = false;
    for (int block = 0; block < 500; ++block) {
      const uint32_t random = Random::state();
      r.Block();
      Parameters p;
      RandomizedParameter* parameters[] = { &p.time, &p.size, &p.shape,
          &p.pitch };
      const PotsAdcChannel knobs[] = { POTS_ADC_CHANNEL_TIME,
          POTS_ADC_CHANNEL_SIZE, POTS_ADC_CHANNEL_SHAPE,
          POTS_ADC_CHANNEL_PITCH };
      const CvAdcChannel cvs[] = { CV_ADC_CHANNEL_TIME, CV_ADC_CHANNEL_SIZE,
          CV_ADC_CHANNEL_SHAPE, CV_ADC_CHANNEL_PITCH };
      for (int i = 0; i < 4; ++i) {
        parameters[i]->base = cv_reader.pot(knobs[i]);
        parameters[i]->attenuverter = cv_reader.pot(
            PotsAdcChannel(POTS_ADC_CHANNEL_TIME_AMOUNT + i));
        parameters[i]->has_cv = true;
        parameters[i]->cv = cv_reader.cv(cvs[i]);
      }
      p.monophonic_mode = false;
      expected.set_pitch_scale(ui.pitch_scale());
      expected.set_delay_mode(ui.delay_mode());
      expected.set_stereo_width(ModulatedStereoWidth(ui.stereo_width(),
          width ? cv_reader.cv(CV_ADC_CHANNEL_ASSIGN) - 0.002f : 0.0f),
          width);
      if (width) {
        CHECK(processor.delay_mode_ == DELAY_MODE_WIDE_DETENT);
        CHECK(processor.processor_digital_.filter_mode_.wide_detent);
        CHECK(processor.processor_vintage_digital_.filter_mode_.wide_detent);
        CHECK(processor.processor_clean_tape_.filter_mode_.wide_detent);
        CHECK(processor.processor_dirty_tape_.filter_mode_.wide_detent);
        CHECK(processor.processor_digital_.granular_player_.width_enabled_);
        CHECK(processor.processor_vintage_digital_.
            granular_player_.width_enabled_);
        CHECK(processor.processor_clean_tape_.granular_player_.width_enabled_);
        CHECK(processor.processor_dirty_tape_.granular_player_.width_enabled_);
        CHECK(processor.processor_digital_.granular_player_.stereo_width_ ==
            expected.processor_digital_.granular_player_.stereo_width_);
        CHECK(processor.processor_vintage_digital_.
            granular_player_.stereo_width_ ==
            expected.processor_digital_.granular_player_.stereo_width_);
        CHECK(processor.processor_clean_tape_.granular_player_.stereo_width_
            == expected.processor_digital_.granular_player_.stereo_width_);
        CHECK(processor.processor_dirty_tape_.granular_player_.stereo_width_
            == expected.processor_digital_.granular_player_.stereo_width_);
      }
      ModulatedParameter d;
      d.base = cv_reader.pot(POTS_ADC_CHANNEL_DENSITY);
      d.cv = cv_reader.cv(CV_ADC_CHANNEL_DENSITY);
      Processor::MixParameters m;
      float mix[3];
      for (int i = 0; i < 3; ++i) {
        mix[i] = ui.mix_parameter(Ui::MixParameter(i)) * 1.005f;
        if (i == 0 && !width) {
          mix[i] += cv_reader.cv(CV_ADC_CHANNEL_ASSIGN) - 0.002f;
        }
        CONSTRAIN(mix[i], 0.0f, 1.0f);
      }
      m.feedback = mix[0];
      m.dry_wet = mix[1];
      m.reverb_amount = mix[2];
      m.output_gate = false;
      FloatFrame in[kMaxCodecBlockSize];
      FloatFrame out[kMaxCodecBlockSize];
      bool freeze[kMaxCodecBlockSize] = { };
      for (size_t i = 0; i < codec.block_size_; ++i) {
        in[i] = 0.0f;
      }
      Random::Seed(random);
      expected.Process(SEED_BUTTON_STATE_LOCKED, NULL, freeze, d, p, m,
          in, out, codec.block_size_);
      // Feedback changes the recording before that audio reaches a grain.
      CHECK(fabsf(processor.processor_digital_.feedback_ -
          expected.processor_digital_.feedback_) < 1.0e-6f);
      for (size_t i = 0; i < codec.block_size_; ++i) {
        float l = out[i].l;
        float right = out[i].r;
        CONSTRAIN(l, -1.0f, 0.999999f);
        CONSTRAIN(right, -1.0f, 0.999999f);
        // One float ULP at full scale, plus integer conversion rounding.
        CHECK(fabs(double(r.out[i].l) - double(l * 2147483648.0f)) <= 256);
        CHECK(fabs(double(r.out[i].r) - double(right * 2147483648.0f)) <= 256);
        nonzero |= fabs(double(r.out[i].l)) > 10000;
      }
    }
    CHECK(nonzero);
    for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
      const AdcCalibrationData& c =
          settings.persistent_data().adc_calibration[i];
      const float voltage = float(r.cv[i]) / 65536.0f * c.scale + c.offset;
      // All CV filters have settled after 500 callbacks.
      CHECK(fabsf(cv_reader.cv(CvAdcChannel(i)) - voltage) < 1.0e-5f);
    }
  }
}

float NextGrainSpeed(Rig* rig) {
  DelayGranularPlayer& player = processor.processor_digital_.granular_player_;
  for (int i = 0; i < 100; ++i) {
    DelayGrain* grain = player.new_grain();
    rig->Block();
    if (player.grain_interval_ <= int(codec.block_size_)) {
      CHECK(!grain->done());
      return fabsf(float(grain->speed_)) / 1024.0f;
    }
  }
  CHECK(false);  // No grain was triggered.
  return 0.0f;
}

// Default ADC transfer only; real-module calibration accuracy is out of scope.
void TestPitchChain() {
  test_checker.Start("TestPitchChain");
  for (int mode = 0; mode < 2; ++mode) {
    Rig r(false, mode != 0);
    r.cv_patched[CV_ADC_CHANNEL_PITCH] = true;
    r.cv_patched[CV_ADC_CHANNEL_DENSITY] = true;
    PotsAdc::values_[POTS_ADC_CHANNEL_PITCH_AMOUNT] = 65535;
    PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 0;
    r.Settle();
    if (mode) {
      r.StartAutomatic();
    }
    const float base = mode ? synth.wavetable_voice_.frequency_ :
        NextGrainSpeed(&r);
    r.cv[CV_ADC_CHANNEL_PITCH] = 26214;  // 1 V: 1/10 ADC range.
    r.Tick(30, true);
    const float octave = mode ? synth.wavetable_voice_.frequency_ :
        NextGrainSpeed(&r);
    // ADC, grain speed quantization and the pot endpoint give <0.01 st error.
    CHECK(fabsf(12.0f * log2f(octave / base) - 12.0f) < 0.01f);
    if (!mode) {
      bool octave_grain = false;
      DelayGranularPlayer& player =
          processor.processor_digital_.granular_player_;
      for (int i = 0; i < 32; ++i) {
        if (!player.grain_[i].done()) {
          octave_grain |= abs(player.grain_[i].speed_ - 2048) <= 2;
        }
      }
      CHECK(octave_grain);
    }
    // At the DENSITY knob endpoint, CV goes to exponential grain FM.
    TriggerGenerator& trigger = mode ? synth.trigger_generator_ :
        processor.trigger_generator_;
    const float before = trigger.phase_;
    r.Block();
    float delta = trigger.phase_ - before;
    if (delta < 0.0f) {
      delta += 1.0f;
    }
    r.cv[CV_ADC_CHANNEL_DENSITY] = 26214;  // 1 V -> 0.2 -> 12 st.
    r.Block();
    const float after = trigger.phase_;
    r.Block();
    float shifted = trigger.phase_ - after;
    if (shifted < 0.0f) {
      shifted += 1.0f;
    }
    // Phase subtraction introduces rounding; this is <0.01 semitone.
    CHECK(fabsf(12.0f * log2f(shifted / delta) - 12.0f) < 0.01f);
  }
}

void TestQuantizedPitchChain() {
  test_checker.Start("TestQuantizedPitchChain");
  Rig r(false, true);
  r.cv_patched[CV_ADC_CHANNEL_PITCH] = true;
  PotsAdc::values_[POTS_ADC_CHANNEL_PITCH_AMOUNT] = 65535;
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 0;
  settings.set_pitch_scale(PITCH_SCALE_FIFTHS);
  r.Settle();
  CHECK(ui.pitch_scale() == PITCH_SCALE_FIFTHS);
  r.cv[CV_ADC_CHANNEL_PITCH] = 30365;  // About 0.367 V, or 4.4 st.
  r.Tick(30, true);
  const float speed = NextGrainSpeed(&r);
  const float expected = stmlib::SemitonesToRatio(7.0f);
  CHECK(fabsf(speed - expected) < 2.0f / 1024.0f);
  settings.SaveState();
  r.Reboot(false);
  CHECK(settings.pitch_scale() == PITCH_SCALE_FIFTHS);
  CHECK(ui.pitch_scale() == PITCH_SCALE_FIFTHS);
}

// SysTick forgets every held quantized note when it publishes a new scale,
// before the audio callback can play it (#441).
void TestPitchScaleForgets() {
  test_checker.Start("TestPitchScaleForgets");
  Rig r(false, false);
  settings.set_pitch_scale(PITCH_SCALE_CHROMATIC);
  r.Settle();
  const uint32_t epoch = quantized_notes_epoch;
  r.Settle();
  CHECK(quantized_notes_epoch == epoch);
  settings.set_pitch_scale(PITCH_SCALE_MAJOR);
  SysTick_Handler();
  CHECK(ui.pitch_scale() == PITCH_SCALE_MAJOR);
  CHECK(quantized_notes_epoch != epoch);
  settings.set_pitch_scale(PITCH_SCALE_OFF);
  r.Settle();
}

// Random intervals reaches the grains: with PITCH's attenurandomizer fully
// counter-clockwise, grains differ by fifths and octaves only.
void TestRandomIntervalsChain() {
  test_checker.Start("TestRandomIntervalsChain");
  int off_grid[2] = { 0, 0 };
  for (int intervals = 0; intervals < 2; ++intervals) {
    Rig r(false, true);
    PotsAdc::values_[POTS_ADC_CHANNEL_PITCH_AMOUNT] = 0;
    PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 0;
    settings.set_random_intervals(RandomIntervals(intervals));
    r.Settle();
    CHECK(ui.random_intervals() == bool(intervals));
    float previous = 12.0f * log2f(NextGrainSpeed(&r));
    for (int i = 0; i < 20; ++i) {
      const float pitch = 12.0f * log2f(NextGrainSpeed(&r));
      // Two offsets on fifths and octaves differ by 0, 5 or 7 semitones,
      // within the grain's 1/1024 speed step.
      float step = fmodf(fabsf(pitch - previous) + 0.05f, 12.0f) - 0.05f;
      off_grid[intervals] += fabsf(step) > 0.04f &&
          fabsf(step - 5.0f) > 0.04f && fabsf(step - 7.0f) > 0.04f;
      previous = pitch;
    }
  }
  printf("Random intervals chain: off the grid %d free, %d intervals\n",
      off_grid[0], off_grid[1]);
  CHECK(off_grid[0] > 10 && off_grid[1] == 0);
}

// Recent notes reaches the grains from the main loop: held PITCH CV notes
// become the only offsets counter-clockwise (#220).
void TestRecentNotesChain() {
  test_checker.Start("TestRecentNotesChain");
  const uint16_t held[3] = { 30365, 27000, 34000 };
  int off_notes[2] = { 0, 0 };
  for (int mode = 0; mode < 2; ++mode) {
    Rig r(false, true);
    r.cv_patched[CV_ADC_CHANNEL_PITCH] = true;
    PotsAdc::values_[POTS_ADC_CHANNEL_PITCH_AMOUNT] = 0;
    PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 0;
    settings.set_random_intervals(
        mode ? RANDOM_INTERVALS_RECENT_NOTES : RANDOM_INTERVALS_OFF);
    r.cv[CV_ADC_CHANNEL_PITCH] = held[0];
    r.Settle();
    float notes[3];
    for (int n = 0; n < 3; ++n) {
      r.cv[CV_ADC_CHANNEL_PITCH] = held[n];
      r.Tick(30, true);
      notes[n] = cv_reader.cv(CV_ADC_CHANNEL_PITCH);
    }
    const float base = cv_reader.pot(POTS_ADC_CHANNEL_PITCH);
    int seen[3] = { 0, 0, 0 };
    for (int i = 0; i < 60; ++i) {
      const float offset = 12.0f * log2f(NextGrainSpeed(&r)) - base;
      bool on_note = false;
      for (int n = 0; n < 3; ++n) {
        if (fabsf(offset - notes[n]) < 0.03f) {
          on_note = true;
          ++seen[n];
        }
      }
      off_notes[mode] += !on_note;
    }
    if (mode) {
      CHECK(seen[0] && seen[1] && seen[2]);
    }
  }
  printf("Recent notes chain: off the notes %d free, %d recent\n",
      off_notes[0], off_notes[1]);
  CHECK(off_notes[0] > 30 && off_notes[1] == 0);
}

// Defined once, with the backup, by stmlib/utils/crc32.h.
uint32_t crc32(uint32_t crc, const void* buf, size_t size);

// A frozen buffer with its CRC over the audio in flash; stock ones, without
// it, aren't restored (#484).
void WriteFrozenHeader(int write_ptr) {
  BackgroundBufferBackup::BufferBackupHeader* header =
      reinterpret_cast<BackgroundBufferBackup::BufferBackupHeader*>(0x08100000);
  memset(header, 0, sizeof(*header));
  header->tag = 0x5a5a5246;
  header->write_ptr = write_ptr;
  header->media = Processor::MEDIA_DIGITAL;
  header->crc_tag = 0x31435243;
  header->crc = crc32(crc32(0, header + 1, kDelayBufferSizeBits / 8),
      header, sizeof(*header));
}

void TestSelfPlayFrozenBackup() {
  test_checker.Start("TestSelfPlayFrozenBackup");
  Rig r(true, true);
  BackgroundBufferBackup::BufferBackupHeader* header =
      reinterpret_cast<BackgroundBufferBackup::BufferBackupHeader*>(0x08100000);
  WriteFrozenHeader(1234);
  settings.mutable_state()->frozen = true;
  settings.SaveState();
  r.Reboot(false);
  CHECK(!synth_mode && ui.freeze_button_state());
  CHECK(*processor.mutable_delay_write_ptr() == 1234);
  r.Settle();
  r.HoldMedia(true);
  CHECK(!synth_mode);  // FREEZE prevents starting and leaves backup intact.
  CHECK(settings.state().frozen);
  test_down[SWITCH_FREEZE] = true;
  r.Tick(10, true);
  test_down[SWITCH_FREEZE] = false;
  r.Tick(10, true);
  CHECK(!ui.freeze_button_state());
  CHECK(!settings.state().frozen);
  r.HoldMedia(true);
  CHECK(synth_mode);
  CHECK(!background_buffer_backup.previous_freeze_state_);
  r.Settle();
  const uint32_t writes = test_writes;
  test_freeze_input = true;
  r.Block();
  r.Advance(10100);
  CHECK(test_writes == writes);  // The main loop skips backup in self-play.
  test_freeze_input = false;
  r.Tick(2, true);
  r.HoldMedia(true);
  CHECK(!synth_mode);
  r.Settle();
  CHECK(!settings.state().frozen);
  CHECK(!background_buffer_backup.previous_freeze_state_);
  CHECK(header->tag == 0x5a5a5246);  // Old flash remains until next save.
}

void TestLegacyPackedStereoBackup() {
  test_checker.Start("TestLegacyPackedStereoBackup");
  const size_t kBankBytes = 256 * 1024;
  const int kBankFrames = kBankBytes / 3;
  const int kWritePtr = 123;
  const uint32_t kCrcTag = 0x31435243;
  const int indices[] = {
    kBankFrames - 1, kBankFrames, 2 * kBankFrames - 1, 2 * kBankFrames
  };
  const size_t offsets[] = {
    kBankBytes - 4, kBankBytes, 2 * kBankBytes - 4, 2 * kBankBytes
  };
  const uint8_t fixture[][3] = {
    { 0x00, 0xf8, 0x7f }, { 0x01, 0xf0, 0xff },
    { 0xff, 0x1f, 0x00 }, { 0x23, 0xb1, 0xcb }
  };
  const IntFrame samples[] = {
    { -2048, 2047 }, { 1, -1 }, { -1, 1 }, { 291, -837 }
  };
  const FloatFrame replacement = { -291 / 2048.0f, 837 / 2048.0f };
  const uint8_t replacement_bytes[] = { 0xdd, 0x5e, 0x34 };
  static uint8_t expected[kDelayBufferSizeBits / 8];
  typedef BackgroundBufferBackup::BufferBackupHeader Header;
  typedef beads::DelayLine<RESOLUTION_12_BIT, kDelayBufferSizeBits / 24, 2> Line;
  const size_t kSaveSteps = sizeof(expected) / sizeof(Header) + 8;
  Header* header = reinterpret_cast<Header*>(0x08100000);
  uint8_t* payload = reinterpret_cast<uint8_t*>(header + 1);

  for (int crc = 0; crc < 2; ++crc) {
    Rig r(false, false);
    memset(header, 0, sizeof(*header));
    memset(expected, 0, sizeof(expected));
    header->tag = 0x5a5a5246;
    header->write_ptr = kWritePtr;
    header->media = Processor::MEDIA_VINTAGE_DIGITAL;
    for (size_t i = 0; i < sizeof(fixture) / sizeof(fixture[0]); ++i) {
      memcpy(expected + offsets[i], fixture[i], sizeof(fixture[i]));
    }
    memcpy(payload, expected, sizeof(expected));
    if (crc) {
      header->crc_tag = kCrcTag;
      // CRC-32 of the legacy payload and header, with its CRC field zero.
      header->crc = 0xdf616b0a;
    }
    settings.mutable_state()->frozen = true;
    CHECK(settings.SaveState());
    r.Reboot(false);
    if (!crc) {
      CHECK(!ui.freeze_button_state());  // Stock's isn't restored (#484).
      continue;
    }
    CHECK(ui.freeze_button_state());
    CHECK(processor.media() == Processor::MEDIA_VINTAGE_DIGITAL);
    CHECK(!processor.mono());
    CHECK(*processor.mutable_delay_write_ptr() == kWritePtr);

    Line& line = processor.processor_vintage_digital_.stereo_delay_line_;
    for (size_t i = 0; i < sizeof(samples) / sizeof(samples[0]); ++i) {
      const FloatFrame frame =
          line.Read<INTERPOLATION_ZOH>(indices[i] - kWritePtr, 0.0f);
      CHECK(frame.l == samples[i].l / 2048.0f
          && frame.r == samples[i].r / 2048.0f);
    }

    background_buffer_backup.Process(false);
    *processor.mutable_delay_write_ptr() = indices[3];
    line.Write(replacement);
    memcpy(expected + offsets[3], replacement_bytes, sizeof(replacement_bytes));
    for (int i = 0; i < 10000; ++i) {
      system_clock.Tick();
    }
    background_buffer_backup.Process(true);
    for (size_t i = 0; background_buffer_backup.busy() &&
         i < kSaveSteps; ++i) {
      background_buffer_backup.Process(true);
    }
    CHECK(!background_buffer_backup.busy());
    CHECK(settings.state().frozen && header->crc_tag == kCrcTag);
    CHECK(memcmp(payload, expected, sizeof(expected)) == 0);
    r.Reboot(false);
    CHECK(ui.freeze_button_state());
    CHECK(*processor.mutable_delay_write_ptr() == indices[3] - 1);
    const FloatFrame restored = line.Read<INTERPOLATION_ZOH>(1, 0.0f);
    CHECK(restored.l == replacement.l && restored.r == replacement.r);
  }
}

// Hermite reads crossing the end of the buffer, with its last item.
template<typename Line>
void ReadBufferEnd(const Line& line, FloatFrame* frames, int count) {
  const int n = Line::MAX_DELAY;
  const int write_ptr = line.write_ptr();
  for (int k = 0; k < count; ++k) {
    const int delay = ((1 - (k + 1) - write_ptr) % n + n) % n;
    frames[k] = line.template Read<INTERPOLATION_HERMITE>(delay, 0.25f);
  }
}

template<typename Line>
void CheckRestoredBufferEnd(Line* line, bool mono) {
  typedef BackgroundBufferBackup::BufferBackupHeader Header;
  Header* header = reinterpret_cast<Header*>(0x08100000);
  Rig r(false, false);
  memset(header, 0, sizeof(*header));
  header->tag = 0x5a5a5246;
  header->media = Processor::MEDIA_VINTAGE_DIGITAL;
  header->mono = mono;
  header->crc_tag = 0x31435243;
  header->crc = crc32(crc32(0, header + 1, kDelayBufferSizeBits / 8),
      header, sizeof(*header));
  settings.mutable_state()->frozen = true;
  CHECK(settings.SaveState());
  r.Reboot(false);
  CHECK(ui.freeze_button_state() && processor.mono() == mono);
  background_buffer_backup.Process(false);
  for (int i = 0; i < Line::MAX_DELAY + 7; ++i) {
    FloatFrame frame;
    frame.l = float(i * 37 % 4001 - 2000) / 4096.0f;
    frame.r = float(i * 53 % 3989 - 1994) / 4096.0f;
    line->Write(frame);
  }
  const int kReads = 8;
  FloatFrame expected[kReads];
  ReadBufferEnd(*line, expected, kReads);
  for (int i = 0; i < 10000; ++i) {
    system_clock.Tick();
  }
  background_buffer_backup.Process(true);
  for (int i = 0; background_buffer_backup.busy() && i < 30000; ++i) {
    background_buffer_backup.Process(true);
  }
  CHECK(!background_buffer_backup.busy() && settings.state().frozen);
  r.Reboot(false);
  CHECK(ui.freeze_button_state());
  FloatFrame restored[kReads];
  ReadBufferEnd(*line, restored, kReads);
  for (int k = 0; k < kReads; ++k) {
    CHECK(restored[k].l == expected[k].l && restored[k].r == expected[k].r);
  }
}

// A restored 12-bit buffer keeps its last item and the copy past its end.
void TestRestoredBufferEnd() {
  test_checker.Start("TestRestoredBufferEnd");
  CheckRestoredBufferEnd(
      &processor.processor_vintage_digital_.stereo_delay_line_, false);
  CheckRestoredBufferEnd(
      &processor.processor_vintage_digital_.mono_delay_line_, true);
}

// A frozen buffer whose audio can't be read: the module starts unfrozen,
// with the processor set from the settings, as without a buffer.
void TestFailedBufferLoad() {
  test_checker.Start("TestFailedBufferLoad");
  Rig r(false, false);
  BackgroundBufferBackup::BufferBackupHeader* header =
      reinterpret_cast<BackgroundBufferBackup::BufferBackupHeader*>(0x08100000);
  memset(header, 0, sizeof(*header));
  header->tag = 0x5a5a5246;
  header->write_ptr = 1234;
  header->media = Processor::MEDIA_DIRTY_TAPE;
  header->mono = true;
  settings.mutable_state()->media = Processor::MEDIA_CLEAN_TAPE;
  settings.mutable_state()->frozen = true;
  settings.SaveState();
  TestFlashDamage(0x08100000 + 32 * 1000);
  r.Reboot(false);
  CHECK(!ui.freeze_button_state());
  r.Settle();
  CHECK(!synth_mode);
  CHECK(processor.media() == Processor::MEDIA_CLEAN_TAPE);
  CHECK(!processor.mono());
  CHECK(settings.state().media == Processor::MEDIA_CLEAN_TAPE);
  TestFlashRepairAll();
}

// Semitones above the synth's root note of the grain the next block starts.
float NextSynthGrainSemitones(Rig* rig) {
  WavetableGranularPlayer& player = synth.wavetable_granular_player_;
  for (int i = 0; i < 400; ++i) {
    WavetableGrain* grain = player.new_grain();
    rig->Block();
    if (player.grain_interval_ <= int(codec.block_size_)) {
      return 12.0f * log2f(
          grain->frequency_ * kSynthSampleRate / kWavetableRootNote);
    }
  }
  CHECK(false);  // No grain was triggered.
  return 0.0f;
}

// Distance in semitones to the nearest note of the scale, in any octave.
float DistanceToScale(float semitones, PitchScale scale) {
  const PitchScaleNotes& notes = kPitchScales[scale - 1];
  const float octave = floorf(semitones / 12.0f) * 12.0f;
  float distance = fabsf(semitones - octave - 12.0f);
  for (int i = 0; i < notes.size; ++i) {
    distance = std::min(distance, fabsf(
        semitones - octave - kPitchScaleNotes[notes.offset + i]));
  }
  return distance;
}

void StartSelfPlay(Rig* r, bool requested) {
  if (requested) {
    r->Settle();
    r->HoldMedia(false);
    RunMainLoop();
  } else {
    r->StartAutomatic();
  }
  CHECK(synth_mode);
  r->Settle();
}

// Grains of 32 triggers: how many are off the scale, and how many pitches.
void SurveySynthGrains(Rig* r, PitchScale scale, int* off_scale,
    int* distinct) {
  float seen[32];
  *off_scale = *distinct = 0;
  for (int i = 0; i < 32; ++i) {
    const float semitones = NextSynthGrainSemitones(r);
    if (DistanceToScale(semitones, scale) > 0.01f) {
      ++*off_scale;
    }
    bool known = false;
    for (int j = 0; j < *distinct; ++j) {
      known |= fabsf(seen[j] - semitones) < 0.05f;
    }
    if (!known) {
      seen[(*distinct)++] = semitones;
    }
  }
}

void TestCustomScaleCallbackChain() {
  test_checker.Start("TestCustomScaleCallbackChain");
  uint8_t block[kProfileSize];
  for (size_t i = 0; i < kProfileSize; ++i) {
    block[i] = kProfileBlock[i];
  }
  const size_t records = 16 + 6 * block[5];
  const size_t bytes = 6 * block[5] + kScaleRecordSize;
  block[6] = bytes & 255;
  block[7] = bytes >> 8;
  block[12] = block[13] = 1;
  uint8_t* scale = block + records;
  memset(scale, 0, kScaleRecordSize);
  scale[0] = 15;
  scale[1] = 3;
  memcpy(scale + 12, "Custom callback", 15);
  const float values[] = { 13.0f, 0.0f, 3.25f, 8.125f };
  for (size_t i = 0; i < 4; ++i) {
    uint32_t bits;
    memcpy(&bits, &values[i], 4);
    const size_t offset = i ? 44 + 4 * (i - 1) : 8;
    for (size_t j = 0; j < 4; ++j) {
      scale[offset + j] = bits >> (8 * j);
    }
  }
  const uint32_t crc = Profile::Crc32(block, 16 + bytes);
  for (size_t i = 0; i < 4; ++i) {
    block[16 + bytes + i] = crc >> (8 * i);
  }
  Rig r(true, true);
  r.cv_patched[CV_ADC_CHANNEL_PITCH] = true;
  r.cv[CV_ADC_CHANNEL_PITCH] = 30365;  // About 4.4 semitones.
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 0;
  PotsAdc::values_[POTS_ADC_CHANNEL_PITCH_AMOUNT] = 32768;
  for (int boot = 0; boot < 2; ++boot) {
    if (boot) {
      r.Reboot(false);
    }
    // The ROM default is immutable in this host binary. Exercise the same
    // Settings::Init overload with a decoded custom block, retaining flash.
    CHECK(settings.Init(false, block));
    if (!boot) {
      settings.set_pitch_scale(PitchScale(15));
      settings.SaveState();
    }
    CHECK(settings.pitch_scale() == 15);
    ui.Init(&settings, &gain_control, &calibrator, &background_buffer_backup);
    ui.LoadOptions();
    StartSelfPlay(&r, true);
    CHECK(ui.pitch_scale() == 15);
    CHECK(synth.wavetable_granular_player_.pitch_scale_ == 15);
    CHECK(fabsf(NextSynthGrainSemitones(&r) - 3.25f) < 0.01f);
  }
  settings.set_synth(SYNTH_PLAITS);
  r.Settle();
  r.Tick(50, true);
  CHECK(plaits_synth.pitch_scale_ == 15);
  bool plaits_note = false;
  for (int i = 0; i < kNumPlaitsVoices; ++i) {
    plaits_note |= fabsf(plaits_synth.patch_[i].note - kPlaitsRootNote - 3.25f)
        < 0.01f;
  }
  CHECK(plaits_note);
  r.left = r.right = true;
  PotsAdc::values_[POTS_ADC_CHANNEL_PITCH_AMOUNT] = 65535;
  r.Settle();
  r.Tick(30, true);
  CHECK(!synth_mode);
  CHECK(processor.processor_digital_.granular_player_.pitch_scale_ == 15);
  const float speed = NextGrainSpeed(&r);
  CHECK(fabsf(speed - stmlib::SemitonesToRatio(3.25f)) < 2.0f / 1024.0f);
  settings.set_spectral(true);
  r.Settle();
  r.Tick(30, true);
  CHECK(processor.spectral());
  CHECK(processor.spectral_processor_.pitch_scale_ == 15);
  CHECK(fabsf(processor.spectral_processor_.parameters_.pitch - 3.25f) < 0.01f);
}

void TestSynthPitchScaleChain() {
  test_checker.Start("TestSynthPitchScaleChain");
  const PitchScale scale = PITCH_SCALE_PENTATONIC_MAJOR;
  for (int requested = 0; requested < 2; ++requested) {
    Rig r(requested != 0, true);
    r.cv_patched[CV_ADC_CHANNEL_PITCH] = true;
    PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 0;
    settings.set_pitch_scale(scale);
    settings.SaveState();
    for (int boot = 0; boot < 2; ++boot) {
      if (boot) {
        r.Reboot(false);  // The saved scale alone must bring it back.
      }
      CHECK(settings.pitch_scale() == scale);
      // Full randomness with no CV: the spread is wide, the grains on scale.
      r.cv[CV_ADC_CHANNEL_PITCH] = 32768;
      r.cv_patched[CV_ADC_CHANNEL_PITCH] = false;
      PotsAdc::values_[POTS_ADC_CHANNEL_PITCH_AMOUNT] = 65535;
      StartSelfPlay(&r, requested != 0);
      CHECK(ui.pitch_scale() == scale);
      int off_scale, distinct;
      SurveySynthGrains(&r, scale, &off_scale, &distinct);
      CHECK(off_scale == 0 && distinct >= 3);
      // Without a scale the same randomness leaves most grains between notes.
      settings.set_pitch_scale(PITCH_SCALE_OFF);
      r.Settle();
      SurveySynthGrains(&r, scale, &off_scale, &distinct);
      CHECK(off_scale >= 16);
      settings.set_pitch_scale(scale);
      r.Settle();

      // Pitch CV alone: the voice follows it exactly, the grains snap.
      r.cv_patched[CV_ADC_CHANNEL_PITCH] = true;
      PotsAdc::values_[POTS_ADC_CHANNEL_PITCH_AMOUNT] = 32768;
      const float cv_semitones[2] = { 4.4f, 5.8f };
      const float snapped[2] = { 3.9996f, 6.9996f };
      for (int i = 0; i < 2; ++i) {
        r.cv[CV_ADC_CHANNEL_PITCH] = uint16_t(
            (60.0f - cv_semitones[i]) * 65536.0f / 120.0f + 0.5f);
        r.Settle();
        const float voice = 12.0f * log2f(
            synth.wavetable_voice_.frequency_ * kSynthSampleRate /
            kWavetableRootNote);
        CHECK(fabsf(voice - cv_semitones[i]) < 0.02f);
        for (int grain = 0; grain < 4; ++grain) {
          CHECK(fabsf(NextSynthGrainSemitones(&r) - snapped[i]) < 0.02f);
        }
      }
    }
  }
}

void TestSynthWidthCallback() {
  test_checker.Start("TestSynthWidthCallback");
  Rig r(false, true);
  settings.set_stereo_width(128);
  settings.set_width_assigned(true);
  r.StartAutomatic();
  CHECK(synth_mode);
  r.cv_patched[CV_ADC_CHANNEL_ASSIGN] = true;
  r.cv[CV_ADC_CHANNEL_ASSIGN] = 30000;
  r.Settle();
  CHECK(synth.wavetable_granular_player_.width_enabled_);
  CHECK(synth.wavetable_granular_player_.stereo_width_ ==
      ModulatedStereoWidth(128,
          cv_reader.cv(CV_ADC_CHANNEL_ASSIGN) - 0.002f));
}

void TestCloudsSwitch() {
  test_checker.Start("TestCloudsSwitch");
  extern bool& clouds_style;
  extern float& reverb_style_gain;
  for (int mode = 0; mode < 2; ++mode) {
    Rig r(false, mode != 0);
    r.audio = 0x20000000;
    PotsAdc::values_[POTS_ADC_CHANNEL_REVERB] = 40000;
    r.Settle();
    if (mode) {
      r.StartAutomatic();
    }
    CHECK(synth_mode == (mode != 0));
    for (int change = 0; change < 2; ++change) {
      const bool requested = change == 0;
      settings.set_clouds_style(requested);
      SysTick_Handler();
      bool switched = false;
      bool faded = false;
      for (int block = 0; block < 100; ++block) {
        const bool previous = clouds_style;
        const float gain = reverb_style_gain;
        r.Block();
        CHECK(fabsf(reverb_style_gain - gain) <= 0.025001f);
        if (previous != clouds_style) {
          switched = true;
          CHECK(gain == 0.0f && reverb_style_gain == 0.0f);
          for (size_t i = 0; i < codec.block_size_; ++i) {
            CHECK(r.out[i].l == 0 && r.out[i].r == 0);
          }
          CHECK(processor.clouds_style_ == requested);
          CHECK(synth.clouds_style_ == requested);
          extern uint16_t reverb_buffer[];
          for (int i = 0; i < 32768; ++i) {
            CHECK(reverb_buffer[i] == 0);
          }
          for (int i = 0; i < 2048; ++i) {
            CHECK(processor.diffuser_buffer_[i] == 0);
          }
        }
        faded |= reverb_style_gain == 0.0f;
      }
      CHECK(switched && faded && clouds_style == requested);
      CHECK(reverb_style_gain == 1.0f);
    }
    settings.set_clouds_style(true);
    settings.SaveState();
    r.Reboot(false);
    CHECK(settings.clouds_style());
    r.Settle();
    CHECK(clouds_style);
  }
}

// The grains wait silent through a reverb change, and while main has yet to
// swap an engine. A running SEED clock keeps its tracking through a short
// hold, also with an edge in the held block; the held samples count toward
// the timeout of one that stopped (#491).
void TestHeldReverbEndsClockTracking() {
  test_checker.Start("TestHeldReverbEndsClockTracking");
  extern float& reverb_style_gain;
  Rig r(false, false);
  r.seed_patched = true;
  settings.mutable_state()->media = Processor::MEDIA_DIGITAL;
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 65535;
  r.Settle();
  CHECK(codec.block_size_ == 12);
  ui.seed_button_locked_ = true;
  TriggerGenerator& trigger = processor.trigger_generator_;
  // A 95 Hz clock, 42 blocks of 12 samples: a missed edge leaves the next
  // one just inside the tracking threshold.
  int block = 0;
  for (int phase = 0; phase < 42; ++phase) {
    for (int i = 0; i < 400 || block % 42 != phase; ++i, ++block) {
      test_seed_input = block % 42 < 21;
      r.Block();
    }
    CHECK(trigger.audio_rate_);
    settings.set_clouds_style(phase % 2 == 0);
    SysTick_Handler();
    bool held = false;
    for (int i = 0; i < 160; ++i, ++block) {
      test_seed_input = block % 42 < 21;
      const float gain = reverb_style_gain;
      r.Block();
      held |= gain == 0.0f;
      CHECK(trigger.audio_rate_);
    }
    CHECK(held);
  }
  // Main has yet to swap an engine, so the hold lasts. A clock running
  // through it keeps every engine's tracking; once it stops, each ends.
  TriggerGenerator* generators[] = { &trigger, &synth.trigger_generator_,
      &plaits_synth.trigger_generator_, &rings_synth.trigger_generator_ };
  CHECK(!transition.Fade());
  for (int i = 0; i < 400 && reverb_style_gain != 0.0f; ++i, ++block) {
    test_seed_input = block % 42 < 21;
    r.Block();
  }
  for (int i = 1; i < 4; ++i) {
    generators[i]->audio_rate_ = generators[i]->accept_pulse_ = true;
    generators[i]->elapsed_since_last_pulse_ = 0;
  }
  for (int i = 0; i < 600; ++i, ++block) {
    test_seed_input = block % 42 < 21;
    r.Block();
  }
  CHECK(reverb_style_gain == 0.0f);
  for (int i = 0; i < 4; ++i) {
    CHECK(generators[i]->audio_rate_);
  }
  test_seed_input = false;
  const int timeout = 4 * trigger.audio_rate_interval_;
  int samples = 0;
  while (trigger.audio_rate_ && samples < 2 * timeout) {
    r.Block();
    samples += codec.block_size_;
  }
  // The last edge may still be in the 2.5 ms SEED delay.
  CHECK(samples <= timeout + 11 * int(codec.block_size_));
  for (int i = 0; i < 4; ++i) {
    CHECK(!generators[i]->audio_rate_ && !generators[i]->accept_pulse_);
  }
  // The next hold counts afresh: a restarted clock keeps its tracking.
  transition.Cancel();
  for (int i = 0; i < 400; ++i, ++block) {
    test_seed_input = block % 42 < 21;
    r.Block();
  }
  CHECK(trigger.audio_rate_);
  settings.set_clouds_style(!settings.clouds_style());
  SysTick_Handler();
  for (int i = 0; i < 160; ++i, ++block) {
    test_seed_input = block % 42 < 21;
    r.Block();
    CHECK(trigger.audio_rate_);
  }
  // A clock that stops before a hold that main then cancels ends four
  // periods after its last edge, held samples included.
  test_seed_input = false;
  CHECK(!transition.Fade());
  int stopped = 0;
  for (int i = 0; i < 200; ++i) {
    r.Block();
    stopped += codec.block_size_;
  }
  CHECK(reverb_style_gain == 0.0f && trigger.audio_rate_);
  transition.Cancel();
  while (trigger.audio_rate_ && stopped < 2 * timeout) {
    r.Block();
    stopped += codec.block_size_;
  }
  CHECK(stopped <= timeout + 11 * int(codec.block_size_));
  r.Settle();
}

// Byte 21 selects the synth; leaving Plaits clears its borrowed delay RAM.
// The Rings stand-in stores its target in RAM.

void* HostInit(uint8_t* ram, size_t ram_size, const PlaitsBlobServices* s) {
  CHECK(ram[0] == 0 && ram[ram_size - 1] == 0);
  return ram;
}

bool HostConfigure(void* context, const RingsSynthTarget* target,
                   const RingsSynthControls* controls, bool entry) {
  ++configure_calls;
  configure_in_audio += in_audio;
  *static_cast<RingsSynthTarget*>(context) = *target;
  return true;
}

void HostRender(void* context, RingsSynthControls* controls, float* out,
                float* aux, size_t size) {
  ++render_calls;
  CHECK(bank_owner == SYNTH_RINGS);
  for (size_t i = 0; i < size; ++i) {
    out[i] = aux[i] = (render_calls & 1) ? 0.25f : -0.25f;
  }
}

inline const RingsSynthTarget& CoreTarget(const uint8_t* ram) {
  return *reinterpret_cast<const RingsSynthTarget*>(ram);
}

// An interrupt the moment the codec resumes.
void BlockOnResume() {
  RigBlock(current_rig);
}

void CheckRetainedSynthBank(Rig* r, SynthEngine next) {
  const SynthEngine previous = playing_synth;
  const SynthEngine owner = bank_owner;
  settings.set_synth(next);
  ui.LoadOptions();
  MainLoopStep();
  CHECK(playing_synth == previous && transition.codec_fade_);
  for (int i = 0; i < 48 && !transition.faded_out(); ++i) {
    r->Block();
  }
  CHECK(playing_synth == previous && transition.faded_out());
  r->Tick(25, true);
  CHECK(playing_synth == next && bank_owner == owner);
  CHECK(!transition.busy());
}

// Rings through those entries: bank 0 changes owner only faded out with the
// codec paused; configure never runs in Process.
void TestRingsSynthOwnership() {
  test_checker.Start("TestRingsSynthOwnership");
  extern uint8_t delay_buffer_1[];
  Rig r(false, true);
  settings.set_synth(SYNTH_RINGS);
  settings.SaveState();
  r.Reboot(false);
  rings_synth.set_entries(&HostInit, &HostConfigure, &HostRender);
  playable_synths = SynthMask(true, true, true);
  ui.set_playable_synths(playable_synths);
  playing_synth = EffectiveSynth(ui.synth(), playable_synths);
  CHECK(playing_synth == SYNTH_RINGS);
  configure_calls = render_calls = configure_in_audio = 0;
  // A used bank: Rings must start from zero.
  memset(delay_buffer_1, 0xa5, 256 * 1024);
  r.Settle();
  r.Advance(10001);
  CHECK(synth_mode && bank_owner == SYNTH_RINGS);
  CHECK(configure_calls == 1);
  r.Settle();
  CHECK(render_calls > 0);
  codec.on_resume_ = &BlockOnResume;

  // FEEDBACK into Disastrous peace: configured by main, faded, once.
  PotsAdc::values_[POTS_ADC_CHANNEL_FEEDBACK] = 65535;
  r.Tick(300, true);
  CHECK(configure_calls == 2);
  CHECK(CoreTarget(delay_buffer_1).core == RINGS_CORE_STRING_SYNTH);
  CHECK(codec.callback_ == &Process);

  CheckRetainedSynthBank(&r, SYNTH_BEADS);
  CheckRetainedSynthBank(&r, SYNTH_RINGS);
  CHECK(configure_calls == 2);

  // Rings -> Plaits takes bank 0; Rings renders no more.
  settings.set_synth(SYNTH_PLAITS);
  ui.LoadOptions();
  // Never a synth on another's bank, even for one block.
  for (int i = 0; i < 400; ++i) {
    RunMainLoop();
    CHECK(playing_synth != SYNTH_PLAITS || bank_owner == SYNTH_PLAITS);
    r.Block();
  }
  CHECK(playing_synth == SYNTH_PLAITS && bank_owner == SYNTH_PLAITS);
  const uint32_t renders = render_calls;
  r.Tick(100, true);
  CHECK(render_calls == renders);
  // Plaits -> Beads keeps Plaits' bank; Beads -> Rings rebuilds Rings.
  CheckRetainedSynthBank(&r, SYNTH_BEADS);
  CheckRetainedSynthBank(&r, SYNTH_PLAITS);
  CheckRetainedSynthBank(&r, SYNTH_BEADS);
  settings.set_synth(SYNTH_RINGS);
  ui.LoadOptions();
  for (int i = 0; i < 400; ++i) {
    RunMainLoop();
    CHECK(playing_synth != SYNTH_RINGS || bank_owner == SYNTH_RINGS);
    r.Block();
  }
  CHECK(playing_synth == SYNTH_RINGS && bank_owner == SYNTH_RINGS);
  CHECK(configure_calls == 3);
  CHECK(render_calls > renders);
  CHECK(codec.callback_ == &Process);

  // Polyphony from feature 42, applied off the interrupt.
  settings.SetFeatureValue(FEATURE_RINGS_POLYPHONY, 2);
  r.Tick(300, true);
  CHECK(CoreTarget(delay_buffer_1).polyphony == 4);
  CHECK(configure_in_audio == 0);

  // FREEZE sustains Rings; polyphony and FEEDBACK changes still apply.
  ui.set_freeze_button_state(true);
  r.Tick(20, true);
  CHECK(ui.should_ignore_state_change());
  settings.SetFeatureValue(FEATURE_RINGS_POLYPHONY, 0);
  for (int i = 0; i < 100 && !rings_synth.configure_pending(); ++i) {
    r.Tick(1, true);
  }
  CHECK(rings_synth.configure_pending());
  // A queued self-play request is dropped under FREEZE, as before.
  ui.gestures_.self_play_requested_ = true;
  RunMainLoop();
  CHECK(!ui.self_play_requested());
  r.Tick(300, true);
  CHECK(CoreTarget(delay_buffer_1).polyphony == 1);
  // The unpatched ASSIGN input's probe would move FEEDBACK between zones.
  r.cv_patched[CV_ADC_CHANNEL_ASSIGN] = true;
  PotsAdc::values_[POTS_ADC_CHANNEL_FEEDBACK] = 0;
  r.Tick(1000, true);
  CHECK(CoreTarget(delay_buffer_1).core == RINGS_CORE_PART);
  CHECK(ui.should_ignore_state_change());
  CHECK(configure_in_audio == 0);
  CHECK(codec.callback_ == &Process);
  ui.set_freeze_button_state(false);
  r.Tick(20, true);

  // Without Rings, a Rings selection plays Beads' synth, never silence.
  playable_synths = SynthMask(true, true, false);
  ui.set_playable_synths(playable_synths);
  r.Tick(20, true);
  CHECK(playing_synth == SYNTH_BEADS);
  CHECK(settings.synth() == SYNTH_RINGS);
  rings_synth.set_entries(NULL, NULL, NULL);
  codec.on_resume_ = NULL;
}

// [A]+FREEZE follows the synth that plays, fallbacks included (#353): the
// Plaits bank, Rings' polyphony, else the profile's action (Buffer trim).
void TestFreezeGestureFollowsPlayingSynth() {
  test_checker.Start("TestFreezeGestureFollowsPlayingSynth");
  const struct {
    uint8_t selected;
    uint8_t playable;
    SynthEngine playing;
  } cases[] = {
    { SYNTH_PLAITS, SynthMask(true, false, true), SYNTH_BEADS },
    { SYNTH_PLAITS, SynthMask(false, false, true), SYNTH_SILENT },
    { SYNTH_PLAITS, SynthMask(false, false, false), SYNTH_SILENT },
    { SYNTH_RINGS, SynthMask(true, true, false), SYNTH_BEADS },
    { SYNTH_RINGS, SynthMask(false, true, false), SYNTH_PLAITS },
    { SYNTH_RINGS, SynthMask(false, false, false), SYNTH_SILENT },
    { SYNTH_BEADS, SynthMask(false, true, true), SYNTH_PLAITS },
    { SYNTH_PLAITS, SynthMask(true, true, true), SYNTH_PLAITS },
    { SYNTH_RINGS, SynthMask(true, true, true), SYNTH_RINGS },
    { SYNTH_BEADS, SynthMask(true, true, true), SYNTH_BEADS },
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    Rig r(false, true);
    settings.set_synth(cases[i].selected);
    settings.SaveState();
    r.Reboot(false);
    rings_synth.set_entries(&HostInit, &HostConfigure, &HostRender);
    playable_synths = cases[i].playable;
    ui.set_playable_synths(playable_synths);
    r.StartAutomatic();
    CHECK(synth_mode && playing_synth == cases[i].playing);
    test_down[SWITCH_FREEZE] = true;
    r.Tick(10, true);
    test_down[SWITCH_FREEZE] = false;
    r.Tick(10, true);
    CHECK(ui.freeze_button_state());
    test_down[SWITCH_MEDIA] = true;
    r.Tick(10, true);
    test_down[SWITCH_FREEZE] = true;
    r.Tick(10, true);
    test_down[SWITCH_FREEZE] = test_down[SWITCH_MEDIA] = false;
    r.Tick(50, true);
    const bool plaits = cases[i].playing == SYNTH_PLAITS;
    const bool rings = cases[i].playing == SYNTH_RINGS;
    CHECK(settings.FeatureValue(FEATURE_PLAITS_BANK) == (plaits ? 1 : 0));
    CHECK(settings.FeatureValue(FEATURE_RINGS_POLYPHONY) == (rings ? 1 : 0));
    // Buffer trim releases FREEZE; the steps keep it.
    CHECK(ui.freeze_button_state() == (plaits || rings));
    CHECK(settings.synth() == cases[i].selected);
    // The UI learns of every change before its next event, swaps included.
    // A change waits for FREEZE's release.
    if (ui.freeze_button_state()) {
      test_down[SWITCH_FREEZE] = true;
      r.Tick(10, true);
      test_down[SWITCH_FREEZE] = false;
      r.Tick(10, true);
    }
    settings.set_synth((cases[i].selected + 1) % SYNTH_SILENT);
    ui.LoadOptions();
    for (int j = 0; j < 400; ++j) {
      RunMainLoop();
      CHECK(ui.playing_synth_ == playing_synth);
      r.Block();
    }
    CHECK(playing_synth == EffectiveSynth(settings.synth(), playable_synths));
    rings_synth.set_entries(NULL, NULL, NULL);
  }
}

void TestPlaitsSynthSelection() {
  test_checker.Start("TestPlaitsSynthSelection");
  extern uint8_t delay_buffer_1[];
  extern uint8_t delay_buffer_2[];
  for (int plaits = 0; plaits < 2; ++plaits) {
    Rig r(false, true);
    settings.set_synth(plaits);
    settings.SaveState();
    r.Reboot(false);
    // DENSITY at noon would play nothing.
    PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 16000;
    CHECK(ui.synth() == bool(plaits));
    r.Settle();
    CHECK(!synth_mode);
    r.Advance(10001);
    CHECK(synth_mode);
    r.Settle();
    // In synth mode nothing but the voices touches the delay memory.
    static uint8_t bank_1[512 * 1024];
    static uint8_t bank_2[256 * 1024];
    memcpy(bank_1, delay_buffer_1, sizeof(bank_1));
    memcpy(bank_2, delay_buffer_2, sizeof(bank_2));
    bool loud = false;
    for (int i = 0; i < 2000; ++i) {
      r.Block();
      for (size_t j = 0; j < codec.block_size_; ++j) {
        loud = loud || fabs(double(r.out[j].l)) > 21474836.0;
      }
    }
    CHECK(loud);
    // Only the selected synth runs.
    const int model = plaits_synth.voice_[plaits_synth.active_voice_].model();
    CHECK(plaits ? model >= 0 : model == -1);
    CHECK(!memcmp(bank_1 + kPlaitsSynthRamSize,
        delay_buffer_1 + kPlaitsSynthRamSize,
        sizeof(bank_1) - kPlaitsSynthRamSize));
    CHECK(!memcmp(bank_2, delay_buffer_2, sizeof(bank_2)));
    r.left = true;
    for (int i = 0; i < 2000 && synth_mode; ++i) {
      RunMainLoop();
      SysTick_Handler();
      if (synth_mode) {
        r.Block();
      }
    }
    CHECK(!synth_mode);
    for (size_t i = 0; i < kPlaitsSynthRamSize; ++i) {
      if (delay_buffer_1[i]) {
        CHECK(false);
        break;
      }
    }
  }
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 32768;
}

// A square wave in, with a main loop step and a SysTick every four blocks.
double RunSquare(Rig* r, int blocks) {
  double energy = 0.0;
  for (int i = 0; i < blocks; ++i) {
    r->audio = (i / 2) & 1 ? 0x10000000 : -0x10000000;
    if (i % 4 == 0) {
      RunMainLoop();
    }
    r->Block();
    if (i % 4 == 3) {
      SysTick_Handler();
    }
    for (size_t j = 0; j < codec.block_size_; ++j) {
      const double l = r->out[j].l / 2147483648.0;
      const double rr = r->out[j].r / 2147483648.0;
      energy += l * l + rr * rr;
    }
  }
  return energy;
}

// Engine fades clear recording; granular restores saved freezes.
// Spectral must never start wavetable synthesis.
// A thaw refused for a low supply is still saved after a trip to Spectral,
// whose engine change restarts the backup (#483).
void TestThawPendingAcrossEngines() {
  test_checker.Start("TestThawPendingAcrossEngines");
  extern uint8_t active_processor_mode;
  Rig r(false, false);
  WriteFrozenHeader(1234);
  settings.mutable_state()->frozen = true;
  CHECK(settings.SaveState());
  r.Reboot(false);
  CHECK(ui.freeze_button_state());
  TestFlash().supply_low = true;
  test_down[SWITCH_FREEZE] = true;
  r.Tick(10, true);
  test_down[SWITCH_FREEZE] = false;
  r.Tick(10, true);
  CHECK(!ui.freeze_button_state() && background_buffer_backup.thaw_pending_);
  RunSquare(&r, 2400);
  settings.set_spectral(true);
  SysTick_Handler();
  for (int i = 0; i < 400 && !processor.spectral(); ++i) {
    RunSquare(&r, 1);
  }
  CHECK(processor.spectral() && background_buffer_backup.thaw_pending_);
  TestFlash().supply_low = false;
  settings.set_spectral(false);
  SysTick_Handler();
  for (int i = 0; i < 4000 && processor.spectral(); ++i) {
    RunSquare(&r, 1);
  }
  RunSquare(&r, 2400);
  CHECK(!processor.spectral());
  r.Advance(10000);  // Retries wait 10 s.
  CHECK(!background_buffer_backup.thaw_pending_);
  r.Reboot(false);
  CHECK(!ui.freeze_button_state() && !settings.state().frozen);
  // The same through Oliverb and a quality change, whose return resets.
  WriteFrozenHeader(1234);
  settings.mutable_state()->frozen = true;
  CHECK(settings.SaveState());
  r.Reboot(false);
  CHECK(ui.freeze_button_state());
  TestFlash().supply_low = true;
  test_down[SWITCH_FREEZE] = true;
  r.Tick(10, true);
  test_down[SWITCH_FREEZE] = false;
  r.Tick(10, true);
  CHECK(background_buffer_backup.thaw_pending_);
  RunSquare(&r, 2400);
  settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_OLIVERB);
  for (int i = 0; i < 4000 && active_processor_mode != PROCESSOR_OLIVERB;
       ++i) {
    RunSquare(&r, 4);  // A SysTick each pass: the UI sees the change.
  }
  CHECK(active_processor_mode == PROCESSOR_OLIVERB);
  settings.mutable_state()->media = (settings.state().media + 1) % 4;
  RunSquare(&r, 400);
  settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_GRANULAR);
  for (int i = 0; i < 4000 && active_processor_mode != PROCESSOR_GRANULAR;
       ++i) {
    RunSquare(&r, 4);  // A SysTick each pass: the UI sees the change.
  }
  RunSquare(&r, 2400);
  CHECK(active_processor_mode == PROCESSOR_GRANULAR);
  CHECK(background_buffer_backup.thaw_pending_);
  TestFlash().supply_low = false;
  r.Advance(10000);
  CHECK(!background_buffer_backup.thaw_pending_);
  r.Reboot(false);
  CHECK(!ui.freeze_button_state() && !settings.state().frozen);
}

// The retry also runs where the granular backup doesn't: in synth mode,
// Spectral, Oliverb and Abyss, only while FREEZE is not held (#483).
void TestLowSupplyThawInOtherEngines() {
  test_checker.Start("TestLowSupplyThawInOtherEngines");
  extern uint8_t active_processor_mode;
  const ProcessorMode engines[] = {
    PROCESSOR_GRANULAR, PROCESSOR_SPECTRAL, PROCESSOR_OLIVERB, PROCESSOR_ABYSS,
    PROCESSOR_RESONESTOR
  };
  for (size_t i = 0; i < sizeof(engines) / sizeof(engines[0]); ++i) {
    Rig r(false, false);
    WriteFrozenHeader(1234);
    settings.mutable_state()->frozen = true;
    CHECK(settings.SaveState());
    r.Reboot(false);
    CHECK(ui.freeze_button_state());
    TestFlash().supply_low = true;
    test_down[SWITCH_FREEZE] = true;
    r.Tick(10, true);
    test_down[SWITCH_FREEZE] = false;
    r.Tick(10, true);
    CHECK(!ui.freeze_button_state() && background_buffer_backup.thaw_pending_);
    if (engines[i] == PROCESSOR_GRANULAR) {
      // Granular's own synth mode, after 10 s without input.
      r.left = r.right = false;
      r.StartAutomatic();
      CHECK(synth_mode);
    } else {
      settings.SetFeatureValue(FEATURE_PROCESSOR, engines[i]);
      r.Settle();
      CHECK(active_processor_mode == engines[i] && !synth_mode);
    }
    CHECK(background_buffer_backup.thaw_pending_);
    TestFlash().supply_low = false;
    if (!synth_mode) {
      // The engine change keeps the retry's 10 s wait.
      r.Advance(1000);
      CHECK(background_buffer_backup.thaw_pending_);
    }
    // Not while FREEZE is held.
    ui.freeze_button_state_ = true;
    r.Tick(1, false);
    r.Advance(20000);
    CHECK(ui.freeze_led_state() && background_buffer_backup.thaw_pending_);
    CHECK(background_buffer_backup.thaw_retries_ == 0);
    ui.freeze_button_state_ = false;
    r.Tick(1, false);
    r.Advance(1);
    CHECK(!background_buffer_backup.thaw_pending_);
    CHECK(active_processor_mode == engines[i]);
    r.Reboot(false);
    CHECK(!ui.freeze_button_state() && !settings.state().frozen);
  }
}

int read_back_led = -1;

// The FREEZE LED as a tick draws it on the first read of the read-back.
void SampleReadBackLed() {
  if (read_back_led < 0 &&
      *reinterpret_cast<const uint32_t*>(0x08100000) != 0xffffffff) {  // The header, good or not.
    read_back_led = 0;
    SysTick_Handler();
    read_back_led = ui.leds_.intensity_[LED_FREEZE];
  }
}

// The save cue lasts through the read-back. A backup that reads back wrong
// then looks like a good one, with "FREEZE during saves" off or on.
void TestFailedBackupLed() {
  test_checker.Start("TestFailedBackupLed");
  for (int setting = 0; setting < 2; ++setting) {
    for (int bad = 0; bad < 2; ++bad) {
      Rig r(false, false);
      settings.SetFeatureValue(FEATURE_SAVE_FREEZE, setting);
      r.Settle();
      TestFlash().miswritten_word = bad ? 0x08100000 : 0;
      ui.freeze_button_state_ = true;
      r.Tick(1, false);
      CHECK(ui.leds_.intensity_[LED_FREEZE] == 255);
      r.Advance(10100);
      CHECK(background_buffer_backup.busy());
      CHECK(ui.leds_.intensity_[LED_FREEZE] == (setting ? 255 : 128));
      read_back_led = -1;
      TestFlash().on_read = &SampleReadBackLed;
      r.Advance(640000);
      TestFlash().on_read = NULL;
      TestFlash().miswritten_word = 0;
      CHECK(read_back_led == (setting ? 255 : 128));
      CHECK(!background_buffer_backup.busy());
      CHECK(ui.leds_.intensity_[LED_FREEZE] == 255);
      CHECK(settings.state().frozen == !bad);
    }
  }
}

void TestSpectralEngine() {
  test_checker.Start("TestSpectralEngine");
  extern float& reverb_style_gain;
  extern uint8_t delay_buffer_1[];
  extern uint8_t delay_buffer_2[];
  Rig r(false, false);
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 65535;
  BackgroundBufferBackup::BufferBackupHeader* header =
      reinterpret_cast<BackgroundBufferBackup::BufferBackupHeader*>(0x08100000);
  WriteFrozenHeader(1234);
  settings.mutable_state()->frozen = true;
  RunSquare(&r, 2400);
  CHECK(!synth_mode && !processor.spectral() && !ui.freeze_button_state());

  settings.set_spectral(true);
  SysTick_Handler();
  CHECK(ui.spectral() && !processor.spectral());
  float gain = reverb_style_gain;
  bool faded = false;
  for (int i = 0; i < 400 && !processor.spectral(); ++i) {
    RunSquare(&r, 1);
    CHECK(reverb_style_gain <= gain);
    gain = reverb_style_gain;
    faded |= gain == 0.0f;
  }
  CHECK(faded && processor.spectral() && codec_transition_frames > 0);
  bool cleared = true;
  for (size_t i = 0; i < 512 * 1024; ++i) {
    cleared = cleared && delay_buffer_1[i] == 0;
  }
  for (size_t i = 0; i < 256 * 1024; ++i) {
    cleared = cleared && delay_buffer_2[i] == 0;
  }
  CHECK(cleared);
  CHECK(settings.state().frozen && header->tag == 0x5a5a5246);

  // Silent while the codec restarts, then back to full level.
  CHECK(RunSquare(&r, 990) == 0.0);
  CHECK(RunSquare(&r, 4000) > 1.0);
  CHECK(reverb_style_gain == 1.0f);
  const SpectralProcessor& spectral = processor.spectral_processor_;
  CHECK(std::isfinite(spectral.feedback_buffer_[0].l) &&
        std::isfinite(spectral.feedback_buffer_[0].r));

  // FREEZE holds the spectrum; nothing is saved to flash.
  const uint32_t writes = test_writes;
  test_freeze_input = true;
  RunSquare(&r, 4);
  CHECK(spectral.parameters_.freeze);
  r.Advance(11000);
  CHECK(test_writes == writes);
  test_freeze_input = false;
  RunSquare(&r, 4);

  // Unpatched inputs do not start the synth, automatically or on a hold.
  // All dry, so the output is silent and the synth's timer runs.
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 0;
  r.left = r.right = false;
  r.Settle();
  r.Advance(11000);
  RunMainLoop();
  CHECK(!synth_mode);
  settings.set_self_play_on_request(true);
  r.HoldMedia(true);
  CHECK(!synth_mode && !ui.self_play_requested());
  r.left = r.right = true;
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 65535;

  // Back to granular: the saved frozen buffer returns, with its own quality
  // even if another was picked meanwhile.
  settings.mutable_state()->media = Processor::MEDIA_CLEAN_TAPE;
  RunSquare(&r, 3000);
  CHECK(processor.spectral() &&
        processor.media() == Processor::MEDIA_CLEAN_TAPE);
  settings.set_spectral(false);
  SysTick_Handler();
  for (int i = 0; i < 400 && processor.spectral(); ++i) {
    RunSquare(&r, 1);
  }
  CHECK(!processor.spectral() && !synth_mode);
  CHECK(ui.freeze_button_state());
  CHECK(*processor.mutable_delay_write_ptr() == 1234);
  RunSquare(&r, 2000);
  CHECK(reverb_style_gain == 1.0f);
  CHECK(processor.media() == Processor::MEDIA_DIGITAL);
  CHECK(settings.state().media == Processor::MEDIA_DIGITAL);
  CHECK(*processor.mutable_delay_write_ptr() == 1234);

  // Starting in spectral leaves the saved buffer in flash.
  settings.set_spectral(true);
  settings.SaveState();
  r.Reboot(false);
  CHECK(processor.spectral() && !ui.freeze_button_state());
  CHECK(settings.state().frozen && header->tag == 0x5a5a5246);
  RunSquare(&r, 4000);
  CHECK(processor.spectral() && !synth_mode);
}

// An erase holds up the main loop for about a second. The interrupt that
// stands in for it keeps the spectral frames coming: no gap (#439).
extern "C" void TIM7_IRQHandler();
Rig* erase_rig;
std::vector<double>* erase_energy;

void RunErase() {
  for (int ms = 0; ms < 1000; ++ms) {
    double energy = 0.0;
    for (int i = 0; i < 4; ++i) {
      erase_rig->audio = i / 2 ? 0x10000000 : -0x10000000;
      erase_rig->Block();
      for (size_t j = 0; j < codec.block_size_; ++j) {
        const double l = erase_rig->out[j].l / 2147483648.0;
        const double r = erase_rig->out[j].r / 2147483648.0;
        energy += l * l + r * r;
      }
    }
    SysTick_Handler();
    // The NVIC takes an enabled TIM7 once SysTick returns.
    TestIrq& irq = TestIrqs()[TIM7_IRQn];
    if (irq.pending && irq.enabled) {
      irq.pending = false;
      TIM7_IRQHandler();
    }
    erase_energy->push_back(energy);
  }
}

void TestSpectralEraseStall() {
  test_checker.Start("TestSpectralEraseStall");
  Rig r(false, false);
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 65535;
  RunSquare(&r, 2400);
  settings.set_spectral(true);
  SysTick_Handler();
  for (int i = 0; i < 400 && !processor.spectral(); ++i) {
    RunSquare(&r, 1);
  }
  CHECK(processor.spectral());
  RunSquare(&r, 8000);
  std::vector<double> energy;
  erase_rig = &r;
  erase_energy = &energy;
  TestFlash().during_erase = &RunErase;
  // Below every other interrupt, so the audio and SysTick preempt it.
  CHECK(TestIrqs()[TIM7_IRQn].enabled && TestIrqs()[TIM7_IRQn].priority == 15);
  CHECK(!TestIrqs()[TIM7_IRQn].pending);
  CHECK(settings.SavePersistentData());
  TestFlash().during_erase = NULL;
  CHECK(energy.size() >= 1000);
  // The quietest 10 ms of each erase past its first frame, against the level
  // just after; the level is still rising slowly.
  const double after = RunSquare(&r, 400) / 10.0;
  double quietest = after;
  for (size_t start = 0; start + 1000 <= energy.size(); start += 1000) {
    for (size_t w = start + 100; w < start + 1000; w += 10) {
      double e = 0.0;
      for (size_t ms = w; ms < w + 10; ++ms) {
        e += energy[ms];
      }
      quietest = std::min(quietest, e);
    }
  }
  printf("Erase: %zu ms, quietest 10 ms %.3g, after %.3g\n",
      energy.size(), quietest, after);
  CHECK(quietest > 0.1 * after);
  // Outside an erase the interrupt leaves a waiting frame to the main loop.
  const STFT& stft = processor.spectral_processor_.phase_vocoder_.stft_[0];
  for (int i = 0; i < 400 && stft.ready_ == stft.done_; ++i) {
    r.Block();
  }
  const size_t done = stft.done_;
  CHECK(stft.ready_ != done);
  TIM7_IRQHandler();
  CHECK(stft.done_ == done);
  // Nor with SER left set and no operation under way.
  FLASH->CR2 |= FLASH_CR_SER;
  SysTick_Handler();
  CHECK(!TestIrqs()[TIM7_IRQn].pending);
  TIM7_IRQHandler();
  CHECK(stft.done_ == done);
  FLASH->CR2 &= ~FLASH_CR_SER;
}

// Codec restarts fade out first (#53): the output steps down to silence
// over about 10 ms instead of stopping at full level.
void TestCodecRestartFade() {
  test_checker.Start("TestCodecRestartFade");
  Rig r(false, false);
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 0;
  r.Settle();
  std::vector<int32_t> peaks;
  r.peaks = &peaks;
  for (int i = 0; i < 400; ++i) {
    r.audio = (i / 2) & 1 ? 0x20000000 : -0x20000000;
    r.Block();
  }
  const int32_t steady = peaks.back();
  CHECK(steady > 0x08000000);
  settings.mutable_state()->media = (settings.state().media + 1) % 4;
  const Processor::Media before = processor.media();
  for (int i = 0; i < 200 && processor.media() == before; ++i) {
    r.audio = (i / 2) & 1 ? 0x20000000 : -0x20000000;
    RunMainLoop();
    r.Block();
  }
  CHECK(processor.media() != before);
  r.peaks = NULL;
  // The last sounding block before the restart is quiet.
  size_t last = peaks.size();
  while (last && peaks[last - 1] == 0) {
    --last;
  }
  CHECK(last > 40);
  printf("Restart fade: steady %d, last %d\n", steady, peaks[last - 1]);
  CHECK(peaks[last - 1] < steady / 8);

  // FREEZE during the fade postpones the restart without leaving silence.
  extern volatile bool& codec_fade;
  extern float& reverb_style_gain;
  r.Settle();
  settings.mutable_state()->media = (settings.state().media + 1) % 4;
  MainLoopStep();
  CHECK(codec_fade);
  test_freeze_input = true;
  for (int i = 0; i < 400; ++i) {
    r.Block();
    MainLoopStep();
  }
  CHECK(!codec_fade && reverb_style_gain == 1.0f);
  test_freeze_input = false;
  r.Settle();
}

// FREEZE after the fade but before the next block still holds the handoff.
void TestFreezeAtHandoff() {
  test_checker.Start("TestFreezeAtHandoff");
  extern volatile bool& codec_fade;
  extern float& reverb_style_gain;
  Rig r(false, false);
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 0;
  for (int gate = 0; gate < 2; ++gate) {
    r.Settle();
    const Processor::Media before = processor.media();
    settings.mutable_state()->media = (before + 1) % 4;
    MainLoopStep();
    CHECK(codec_fade);
    for (int i = 0; i < 200 && reverb_style_gain > 0.0f; ++i) {
      r.Block();
    }
    CHECK(reverb_style_gain == 0.0f && !ui.freeze_led_state());
    if (gate) {
      test_freeze_input = true;
    } else {
      ui.freeze_button_state_ = true;
    }
    MainLoopStep();
    CHECK(processor.media() == before && !codec_fade);
    for (int i = 0; i < 100; ++i) {
      r.Block();
      MainLoopStep();
    }
    CHECK(processor.media() == before && reverb_style_gain == 1.0f);
    test_freeze_input = false;
    ui.freeze_button_state_ = false;
    for (int i = 0; i < 400 && processor.media() == before; ++i) {
      r.Block();
      MainLoopStep();
    }
    CHECK(processor.media() != before);
  }
  r.Settle();
}

// FREEZE gated or held from power-up, with no frozen recording, still starts
// the audio (#467).
void TestFreezeAtBoot() {
  test_checker.Start("TestFreezeAtBoot");
  Rig r(false, false);
  for (int button = 0; button < 2; ++button) {
    r.Reboot(false, button);
    // Init never reads the gate pin; it is high from the first main pass.
    test_freeze_input = !button;
    CHECK(!codec.running_ && !transition.codec_running());
    std::vector<int32_t> peaks;
    r.peaks = &peaks;
    for (int ms = 0; ms < 600; ++ms) {
      r.audio = ms & 1 ? 0x20000000 : -0x20000000;
      r.Tick(1, true);
    }
    r.peaks = NULL;
    CHECK(codec.running_ && codec.callback_ == &Process);
    CHECK(peaks.size() > 2000 && peaks.back() > 0x08000000);
    CHECK(button || ui.freeze_led_state());
    test_freeze_input = false;
    test_down[SWITCH_FREEZE] = false;
    r.Settle();
  }
}

// A change at the same sample rate keeps the converter clocked (#53): only
// rate changes use the reset-held restart sequence.
void TestCodecRestartRetry() {
  test_checker.Start("TestCodecRestartRetry");
  Rig r(false, false);
  r.Settle();
  const int restarts = codec.restarts_;
  codec.fail_restart_ = true;
  settings.mutable_state()->media = Processor::MEDIA_VINTAGE_DIGITAL;
  for (int i = 0; i < 200 && codec.running_; ++i) {
    r.Tick(1, true);
  }
  CHECK(!codec.running_ && codec.callback_ == NULL);
  codec.fail_restart_ = false;
  r.Tick(50, true);
  CHECK(!codec.running_);
  r.Tick(350, true);
  CHECK(codec.running_ && codec.callback_ == &Process);
  CHECK(codec.restarts_ == restarts + 1);
  CHECK(codec.previous_sample_rate_ == 0);
  CHECK(codec.sample_rate_ == int(processor.sample_rate()));
  CHECK(codec_transition_frames == 0);
}

void TestCodecKeepsClocks() {
  test_checker.Start("TestCodecKeepsClocks");
  Rig r(false, false);
  r.Settle();
  const Processor::Media media[] = {
    Processor::MEDIA_DIGITAL,
    Processor::MEDIA_CLEAN_TAPE,
    Processor::MEDIA_VINTAGE_DIGITAL,
    Processor::MEDIA_DIRTY_TAPE,
    Processor::MEDIA_DIGITAL,
  };
  for (size_t i = 0; i < sizeof(media) / sizeof(media[0]); ++i) {
    const int previous_rate = codec.sample_rate_;
    const int starts = codec.starts_;
    const int stops = codec.stops_;
    const int previous_restarts = codec.restarts_;
    settings.mutable_state()->media = media[i];
    for (int j = 0; j < 200 && processor.media() != media[i]; ++j) {
      RunMainLoop();
      r.Block();
    }
    CHECK(processor.media() == media[i]);
    CHECK(codec.callback_ == &Process);
    const int rate = int(processor.sample_rate());
    const int restarts = rate == previous_rate ? 0 : 1;
    CHECK(codec.sample_rate_ == rate);
    CHECK(codec.starts_ == starts);
    CHECK(codec.stops_ == stops);
    CHECK(codec.restarts_ == previous_restarts + restarts);
    if (restarts) {
      CHECK(codec.previous_sample_rate_ == previous_rate);
    }
    CHECK(codec.block_size_ == size_t(rate / 4000));
    CHECK(codec.running_);
    CHECK(codec.idle_stops_ == 0);
    r.Settle();
  }
}

uint8_t factory_profile[kProfileSize];
bool factory_profile_read;

// The factory profile plus Fixed entries, as feature/value pairs.
void BuildProfile(uint8_t* block, const uint8_t* pairs, size_t count) {
  if (!factory_profile_read) {
    for (size_t i = 0; i < kProfileSize; ++i) {
      factory_profile[i] = kProfileBlock[i];
    }
    factory_profile_read = true;
  }
  memcpy(block, factory_profile, kProfileSize);
  for (size_t i = 0; i < count; ++i) {
    const uint8_t entry[] = {
      pairs[2 * i], PROFILE_FIXED, pairs[2 * i + 1], 0, 0, 0
    };
    // A factory entry for the same feature is replaced.
    uint8_t* target = block + 16 + 6 * block[5];
    for (int j = 0; j < block[5]; ++j) {
      if (block[16 + 6 * j] == pairs[2 * i]) {
        target = block + 16 + 6 * j;
      }
    }
    if (target == block + 16 + 6 * block[5]) {
      ++block[5];
    }
    memcpy(target, entry, sizeof(entry));
  }
  const size_t bytes = 6 * block[5];
  block[6] = bytes & 255;
  block[7] = bytes >> 8;
  const uint32_t crc = Profile::Crc32(block, 16 + bytes);
  for (size_t i = 0; i < 4; ++i) {
    block[16 + bytes + i] = crc >> (8 * i);
  }
}

// Writes a profile into the firmware's own block, as a profile update does.
void FlashProfile(const uint8_t* block) {
  const uintptr_t start = reinterpret_cast<uintptr_t>(kProfileBlock);
  const uintptr_t page = start & ~uintptr_t(4095);
  CHECK(!mprotect(reinterpret_cast<void*>(page), start + kProfileSize - page,
      PROT_READ | PROT_WRITE));
  volatile uint8_t* target = const_cast<volatile uint8_t*>(kProfileBlock);
  for (size_t i = 0; i < kProfileSize; ++i) {
    target[i] = block[i];
  }
}

// Powers on through Init() with Fixed entries, then restores the factory
// profile block for later tests.
void BootWithProfile(Rig* r, const uint8_t* pairs, size_t count) {
  uint8_t block[kProfileSize];
  BuildProfile(block, pairs, count);
  FlashProfile(block);
  r->Reboot(false);
  FlashProfile(factory_profile);
}

// Bandwidth reaches the grains only if a profile sets it (#413).
void TestBandwidthProfile() {
  test_checker.Start("TestBandwidthProfile");
  Rig r(false, false);
  const uint16_t flag = Processor::OPTION_FLAG_GRAIN_BANDWIDTH;
  r.Settle();
  CHECK(!(processor.options_ & flag));
  uint8_t pair[] = { FEATURE_BANDWIDTH, 1 };
  BootWithProfile(&r, pair, 1);
  CHECK(!settings.profile_locked());
  CHECK(processor.options_ & flag);
  // A value from later firmware refuses the whole profile.
  pair[1] = 2;
  BootWithProfile(&r, pair, 1);
  CHECK(!(processor.options_ & flag));
  pair[1] = 0;
  BootWithProfile(&r, pair, 1);
  CHECK(!(processor.options_ & flag));
}

// A reconfigure empties the filter: here into Abyss and back, at the same
// quality (#413).
void TestBandwidthReconfigure() {
  test_checker.Start("TestBandwidthReconfigure");
  extern uint8_t active_processor_mode;
  Rig r(false, false);
  const uint8_t pair[] = { FEATURE_BANDWIDTH, 1 };
  BootWithProfile(&r, pair, 1);
  PotsAdc::values_[POTS_ADC_CHANNEL_SIZE_AMOUNT] = 0;
  r.Settle();
  CHECK(!processor.bandwidth_filter_.bypassed());
  const Processor::Media media = processor.media();
  settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_ABYSS);
  r.Settle();
  CHECK(active_processor_mode == PROCESSOR_ABYSS);
  CHECK(processor.bandwidth_filter_.bypassed());
  settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_GRANULAR);
  r.Settle();
  CHECK(active_processor_mode == PROCESSOR_GRANULAR);
  CHECK(processor.media() == media);
  CHECK(!processor.bandwidth_filter_.bypassed());
}

// Each flash operation of a save sees one calibration in use: fine TIME CV
// follows the TIME channel's (#481).
int fine_time_mismatches = 0;

void CheckFineTimeCv() {
  const AdcCalibrationData& c =
      settings.persistent_data().adc_calibration[CV_ADC_CHANNEL_TIME];
  if (cv_reader.fine_time_cv_.offset != c.offset * 0.125f ||
      cv_reader.fine_time_cv_.scale != c.scale * 0.125f) {
    ++fine_time_mismatches;
  }
}

void TestFineTimeCvProfile() {
  test_checker.Start("TestFineTimeCvProfile");
  Rig r(false, false);
  const uint8_t time_cv_range = 55;
  for (uint8_t value = 0; value < 2; ++value) {
    const uint8_t pair[] = { time_cv_range, value };
    BootWithProfile(&r, pair, 1);
    CHECK(!settings.profile_locked());
    r.cv_patched[CV_ADC_CHANNEL_TIME] = true;
    r.cv_patched[CV_ADC_CHANNEL_SIZE] = true;
    const uint16_t steps[] = { 16384, 32768, 49152 };
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
      r.cv[CV_ADC_CHANNEL_TIME] = r.cv[CV_ADC_CHANNEL_SIZE] = steps[i];
      r.Tick(16, true);
      const AdcCalibrationData* c = settings.persistent_data().adc_calibration;
      const float raw = float(steps[i]) / 65536.0f;
      const float time = raw * c[CV_ADC_CHANNEL_TIME].scale +
          c[CV_ADC_CHANNEL_TIME].offset;
      const float size = raw * c[CV_ADC_CHANNEL_SIZE].scale +
          c[CV_ADC_CHANNEL_SIZE].offset;
      CHECK(fabsf(cv_reader.cv(CV_ADC_CHANNEL_TIME) -
          time * (value ? 0.125f : 1.0f)) < 1.0e-6f);
      CHECK(fabsf(cv_reader.cv(CV_ADC_CHANNEL_SIZE) - size) < 1.0e-6f);
    }
    const float previous = cv_reader.cv(CV_ADC_CHANNEL_TIME);
    calibrator.Start();
    normalization_detector.Start();
    AdcCalibrationData& c =
        calibrator.calibration_data_[CV_ADC_CHANNEL_TIME];
    c.offset += 0.0625f;
    fine_time_mismatches = 0;
    TestFlash().after_operation = value ? &CheckFineTimeCv : NULL;
    CHECK(calibrator.Save());
    TestFlash().after_operation = NULL;
    CHECK(fine_time_mismatches == 0);
    r.Tick(16, true);
    CHECK(fabsf(cv_reader.cv(CV_ADC_CHANNEL_TIME) - previous -
        0.0625f * (value ? 0.125f : 1.0f)) < 1.0e-6f);
    Settings loaded;
    CHECK(loaded.Init(false));
    CHECK(loaded.persistent_data().adc_calibration[CV_ADC_CHANNEL_TIME].
        offset == c.offset);
    calibrator.Start();
    normalization_detector.Start();
    c.offset += 0.0625f;
    TestFlash().supply_low = true;
    CHECK(!calibrator.Save());
    TestFlash().supply_low = false;
    r.Tick(16, true);
    CHECK(fabsf(cv_reader.cv(CV_ADC_CHANNEL_TIME) - previous -
        0.0625f * (value ? 0.125f : 1.0f)) < 1.0e-6f);
    r.cv[CV_ADC_CHANNEL_TIME] = 0;
    r.Tick(16, true);
    CHECK(cv_reader.cv(CV_ADC_CHANNEL_TIME) == (value ? 0.2f : 1.6f));
    calibrator.Start();
    normalization_detector.Start();
    c.scale = -3.4f;
    CHECK(calibrator.Save());
    r.cv[CV_ADC_CHANNEL_TIME] = 65535;
    r.Tick(16, true);
    CHECK(cv_reader.cv(CV_ADC_CHANNEL_TIME) == (value ? -0.2f : -1.6f));
  }
}

// Loads the factory profile plus Fixed entries, as feature/value pairs.
void FixedFeaturesProfile(const uint8_t* pairs, size_t count) {
  uint8_t block[kProfileSize];
  BuildProfile(block, pairs, count);
  CHECK(settings.Init(false, block));
  CHECK(!settings.profile_locked());
  ui.Init(&settings, &gain_control, &calibrator, &background_buffer_backup);
  ui.LoadOptions();
  for (size_t i = 0; i < count; ++i) {
    CHECK(settings.FeatureValue(ProfileFeature(pairs[2 * i])) ==
        pairs[2 * i + 1]);
  }
}

// Loads the factory profile plus one Fixed entry with value 1.
void FixedFeatureProfile(ProfileFeature feature) {
  const uint8_t pair[] = { uint8_t(feature), 1 };
  FixedFeaturesProfile(pair, 1);
}

// The level changes only the synth's final audio, leaving gates and input gain.
std::vector<int32_t> SynthLevelOutput(int level, bool gate) {
  Rig r(false, false);
  const uint8_t pair[] = { FEATURE_SYNTH_LEVEL, uint8_t(level) };
  BootWithProfile(&r, pair, 1);
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 0;
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 0;
  r.Settle();
  settings.mutable_state()->gate_output_mode = gate;
  const int input_gain = settings.state().gain;
  Random::Seed(0x21);
  ConfigureAndStartCodec(true, false, false);
  CHECK((codec.callback_ == &Process) == (level == 0));
  std::vector<int32_t> samples;
  for (int block = 0; block < 1200; ++block) {
    r.Block();
    if (block >= 1100) {
      for (size_t i = 0; i < codec.block_size_; ++i) {
        samples.push_back(r.out[i].l);
        samples.push_back(r.out[i].r);
      }
    }
  }
  CHECK(settings.state().gain == input_gain);
  SwapPaused(bank_owner, playing_synth);
  CHECK((codec.callback_ == &Process) == (level == 0));
  ConfigureAndStartCodec(false, false, false);
  CHECK(codec.callback_ == &Process);
  return samples;
}

void TestSynthLevel() {
  test_checker.Start("TestSynthLevel");
  for (int gate = 0; gate < 2; ++gate) {
    const std::vector<int32_t> stock = SynthLevelOutput(0, gate);
    bool audible = false;
    bool has_gate = false;
    for (size_t i = 0; i < stock.size(); i += 2) {
      audible |= stock[i] != 0;
      has_gate |= stock[i + 1] != 0;
    }
    CHECK(audible);
    CHECK(!gate || has_gate);
    for (int level = 1; level < 4; ++level) {
      const std::vector<int32_t> trimmed = SynthLevelOutput(level, gate);
      CHECK(trimmed.size() == stock.size());
      const int divisor = 1 << level;
      bool matches = trimmed.size() == stock.size();
      for (size_t i = 0; i < stock.size() && matches; i += 2) {
        matches = trimmed[i] == stock[i] / divisor &&
            trimmed[i + 1] == stock[i + 1] / (gate ? 1 : divisor);
      }
      CHECK(matches);
    }
  }
}

// Tail handling is a profile choice; the codec transition remains the same.
void SynthTailProfile() {
  FixedFeatureProfile(FEATURE_SYNTH_TAIL);
}

void TestSynthStopClearsReverb() {
  test_checker.Start("TestSynthStopClearsReverb");
  extern uint16_t reverb_buffer[];
  for (int clear = 0; clear < 2; ++clear) {
    for (int plaits = 0; plaits < 2; ++plaits) {
      for (int path = 0; path < 3; ++path) {
        Rig r(path == 1, true);
        if (clear) {
          SynthTailProfile();
          if (!plaits && !path) {
            settings.SaveState();
            CHECK(settings.FeatureValue(FEATURE_SYNTH_TAIL) == 1);
            SynthTailProfile();  // Same profile after a saved-state reload.
          }
        } else {
          CHECK(settings.profile().entry(FEATURE_SYNTH_TAIL).state ==
              PROFILE_OFF);
          CHECK(settings.FeatureValue(FEATURE_SYNTH_TAIL) == 0);
        }
        settings.set_synth(plaits);
        ui.LoadOptions();
        PotsAdc::values_[POTS_ADC_CHANNEL_REVERB] = 60000;
        // DENSITY at noon would play nothing.
        PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 16000;
        StartSelfPlay(&r, path == 1);
        CHECK(synth_mode);
        r.Tick(500, true);
        bool used = false;
        for (int i = 0; i < 32768 && !used; ++i) {
          used = reverb_buffer[i] != 0;
        }
        CHECK(used);
        const int starts = codec.starts_;
        const int stops = codec.stops_;
        if (path == 0) {
          r.left = true;
        } else if (path == 1) {
          r.HoldMedia(false);
        } else {
          settings.set_spectral(true);
        }
        for (int i = 0; i < 2000 && synth_mode; ++i) {
          r.Tick(1, true);
        }
        CHECK(!synth_mode && codec_transition_frames > 0);
        CHECK(processor.spectral() == (path == 2));
        CHECK(codec.starts_ == starts && codec.stops_ == stops);
        CHECK(codec.idle_stops_ == 0);
        bool empty = true;
        for (int i = 0; i < 32768 && empty; ++i) {
          empty = reverb_buffer[i] == 0;
        }
        CHECK(empty == bool(clear));
      }
    }
  }
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 32768;
}

void TestPitchNotchLaw() {
  test_checker.Start("TestPitchNotchLaw");
  Rig r(false, false);
  r.Settle();
  settings.SetFeatureValue(FEATURE_PITCH_NOTCH, 1);
  // Boundaries in raw ADC units, both directions, plus both knob ends.
  const uint16_t raw[] = {
    32768, 34580, 34620, 34730, 34580,
    59900, 60130, 61890, 61950, 62060, 61890,
    65535, 65250, 65420, 0, 235, 400
  };
  const bool expected[] = {
    true, true, true, false, true,
    false, true, true, true, false, true,
    true, false, true, true, true, false
  };
  for (int sign = 0; sign < 2; ++sign) {
    cv_reader.pitch_on_notch_ = false;
    for (size_t i = 0; i < sizeof(raw) / sizeof(raw[0]); ++i) {
      PotsAdc::values_[POTS_ADC_CHANNEL_PITCH] = sign ? 65535 - raw[i] : raw[i];
      MonitorStateChange();
      ui.UpdateLeds();
      CHECK(ui.pitch_on_notch_ == expected[i]);
      CHECK((ui.leds_.intensity_[LED_MEDIA_R] == 0 &&
          ui.leds_.intensity_[LED_MEDIA_G] == 0 &&
          ui.leds_.intensity_[LED_MEDIA_B] == 255) == expected[i]);
    }
  }
}

void TestSeedReplugDiscardsDelayedGate() {
  test_checker.Start("TestSeedReplugDiscardsDelayedGate");
  Rig r(false, false);
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 32768;
  r.Settle();
  // Control the detector's decision independently of the audio callback.
  normalization_detector.Stop();
  bool& normalized = normalization_detector.normalized_[
      NORMALIZATION_DETECTOR_CHANNEL_SEED];
  r.seed_patched = true;
  normalized = false;
  test_seed_input = true;
  r.Block();
  CHECK(!ui.seed_led_state_);

  r.seed_patched = false;
  test_seed_input = false;
  normalization_detector.prescaler_count_ = 1;
  normalization_detector.decision_count_ =
      NormalizationDetector::kProbeSequenceDuration - 1;
  normalization_detector.mismatch_count_[NORMALIZATION_DETECTOR_CHANNEL_SEED] = 0;
  r.Block();
  CHECK(normalized);
  normalization_detector.Stop();
  r.seed_patched = true;
  normalized = false;

  const int pulses = processor.trigger_generator_.pulse_count_;
  for (int i = 0; i < 12; ++i) {
    r.Block();
    CHECK(!ui.seed_led_state_);
  }
  CHECK(processor.trigger_generator_.pulse_count_ == pulses);

  // A new patched pulse still traverses the 2.5 ms delay.
  test_seed_input = true;
  r.Block();
  test_seed_input = false;
  for (int i = 0; i < 8; ++i) {
    r.Block();
    CHECK(!ui.seed_led_state_);
  }
  r.Block();
  CHECK(ui.seed_led_state_);
  r.Block();
  CHECK(ui.seed_led_state_);
  r.Block();
  CHECK(!ui.seed_led_state_);
  CHECK(processor.trigger_generator_.pulse_count_ == (pulses + 1) % 48);
}

// Off identity is checked against the release executable's existing audio
// hashes. Comparing two profiles through ApplyProfile is not independent.
void TestSeedLatchPatched() {
  test_checker.Start("TestSeedLatchPatched");
  Rig r(false, false);
  r.seed_patched = true;
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 0;
  r.Settle();
  ui.seed_button_locked_ = true;
  for (int mode = 0; mode < 4; ++mode) {
    settings.SetFeatureValue(FEATURE_SEED_LATCH, mode);
    SysTick_Handler();  // The UI publishes the page's or the saved value.
    MonitorStateChange();
    CHECK(seed_latch_mode == mode);
    // Feed actual callback edges, checking the generator selected by the
    // foreground cache and ensuring Ignore cannot light the trigger LED.
    const int ignored_before =
        processor.trigger_generator_.elapsed_since_last_pulse_;
    test_seed_input = true;
    for (int i = 0; i < 30; ++i) {
      r.Block();
    }
    if (mode == 1) {
      CHECK(!ui.seed_led_state_);
      CHECK(processor.trigger_generator_.elapsed_since_last_pulse_ ==
          ignored_before);
    }
    test_seed_input = false;
    for (int i = 0; i < 30; ++i) {
      r.Block();
    }
    if (mode) {
      CHECK(NextGrainSpeed(&r) > 0.0f);
    }
  }
  // Inspect rendered triggers, not an incidental divider counter.
  for (int mode = 0; mode < 4; ++mode) {
    TriggerGenerator generator;
    generator.Init(48000.0f);
    TriggerGenerator::Output out[256];
    GateFlags edges[256];
    std::fill(edges, edges + 256, GATE_FLAG_LOW);
    edges[64] = GateFlags(GATE_FLAG_HIGH | GATE_FLAG_RISING);
    const SeedButtonState state = mode
        ? SeedButtonState(SEED_BUTTON_STATE_IGNORE + mode - 1)
        : SEED_BUTTON_STATE_LOCKED;
    generator.Render(state, edges, 0.0f, 0.0f, 0.0f, out, 256);
    int triggers = 0;
    for (int i = 0; i < 256; ++i) {
      triggers += out[i].trigger;
    }
    CHECK(triggers > 0);
    if (mode == 1) {
      CHECK(!out[64].trigger);
    }
    if (mode == 2) {
      CHECK(out[64].phase < 0.01f && out[64].trigger);
    }
    if (mode == 3) {
      CHECK(out[64].trigger && out[64].phase > 0.1f);
    }
    // At noon Sync and Add insert a grain; Ignore keeps the clock still.
    generator.Init(48000.0f);
    generator.Render(state, edges, 0.5f, 0.0f, 0.0f, out, 256);
    if (mode) {
      CHECK(out[64].trigger == (mode != 1));
    }
  }
  // With no cable, attacks never reach the SEED path.
  r.seed_patched = false;
  r.Settle();
  settings.SetFeatureValue(FEATURE_SEED_LATCH, 3);
  SysTick_Handler();
  MonitorStateChange();
  CHECK(normalization_detector.normalized(NORMALIZATION_DETECTOR_CHANNEL_SEED));
  settings.set_attack_mode(ATTACK_MODE_SNAP_AND_TRIGGER);
  ui.LoadOptions();
  const int before = processor.trigger_generator_.elapsed_since_last_pulse_;
  r.Block();
  CHECK(processor.trigger_generator_.elapsed_since_last_pulse_ == before);
}

// In delay mode only the Ignore latch option runs on the knob (#574).
void TestDelaySeedLatchModes() {
  test_checker.Start("TestDelaySeedLatchModes");
  Rig r(false, false);
  r.seed_patched = true;
  PotsAdc::values_[POTS_ADC_CHANNEL_SIZE] = 65535;
  r.Settle();
  r.Tick(2000, true);
  CHECK(processor.delay_active());
  ui.seed_button_locked_ = true;
  for (int mode = 0; mode < 4; ++mode) {
    settings.SetFeatureValue(FEATURE_SEED_LATCH, mode);
    SysTick_Handler();
    MonitorStateChange();
    for (int i = 0; i < 4000; ++i) {
      test_seed_input = i % 200 < 100;
      r.Block();
      if (i % 100 == 0) {
        MonitorStateChange();
      }
    }
    CHECK(processor.delay_active());
    CHECK(processor.delay_controller_.test_synchronized() == (mode != 1));
  }
  test_seed_input = false;
}

// True if OUT R is a high gate anywhere in the last block.
bool GateHigh(const Rig& r) {
  for (size_t i = 0; i < codec.block_size_; ++i) {
    if (std::abs(r.out[i].r) > (1 << 28)) {
      return true;
    }
  }
  return false;
}

// OUT R holds a Sync or Add edge for 1 ms in every engine with grains or
// notes (#581). Without the latch, it follows a short SEED pulse as stock.
// A held gate is not left over after audio output or an engine swap.
void TestOutputGateMinimumLength() {
  test_checker.Start("TestOutputGateMinimumLength");
  // 4 is granular with processor options on, 5 with OUT R divided by 2.
  for (int variant = 0; variant < 6; ++variant) {
    const int engine = variant < 4 ? variant : 0;
    int longest[3];
    for (int mode = 0; mode < 3; ++mode) {
      Rig r(false, engine > 0);
      r.seed_patched = true;
      const SynthEngine wanted = engine == 3 ? SYNTH_RINGS :
          (engine == 2 ? SYNTH_PLAITS : SYNTH_BEADS);
      settings.set_synth(wanted);
      settings.mutable_state()->gate_output_mode = 1;
      settings.SaveState();
      r.Reboot(false);
      if (engine == 3) {
        // Rings plays through the host core, as in TestRingsSynthOwnership.
        rings_synth.set_entries(&HostInit, &HostConfigure, &HostRender);
        playable_synths = SynthMask(true, true, true);
        ui.set_playable_synths(playable_synths);
        playing_synth = EffectiveSynth(ui.synth(), playable_synths);
      }
      if (engine) {
        r.StartAutomatic();
        CHECK(synth_mode && playing_synth == wanted);
      } else {
        r.Settle();
      }
      if (variant == 4) {
        processor.set_gentle_mix(true);
      } else if (variant == 5) {
        processor.set_output_division(2);
      }
      ui.seed_button_locked_ = mode > 0;
      // Off, Sync and Add; unlatched first.
      settings.SetFeatureValue(FEATURE_SEED_LATCH, mode ? mode + 1 : 0);
      SysTick_Handler();
      r.Settle();
      int run = 0;
      longest[mode] = 0;
      for (int block = 0; block < 600; ++block) {
        test_seed_input = block % 100 == 50;
        r.Block();
        for (size_t i = 0; i < codec.block_size_; ++i) {
          run = std::abs(r.out[i].r) > (1 << 28) ? run + 1 : 0;
          longest[mode] = std::max(longest[mode], run);
        }
      }
      // Interrupted as its gate starts: 0 by audio output, 1 by the call an
      // engine swap makes.
      for (int interrupt = 0; mode && interrupt < 2; ++interrupt) {
        bool high = false;
        for (int block = 0; block < 600 && !high; ++block) {
          test_seed_input = block % 100 == 50;
          r.Block();
          high = GateHigh(r);
        }
        CHECK(high);
        test_seed_input = false;
        if (interrupt) {
          transition.EndClockTracking();
        } else {
          settings.mutable_state()->gate_output_mode = 0;
          for (int block = 0; block < 100; ++block) {
            r.Block();
          }
          settings.mutable_state()->gate_output_mode = 1;
        }
        bool left_over = false;
        for (int block = 0; block < 100; ++block) {
          r.Block();
          left_over |= GateHigh(r);
        }
        CHECK(!left_over);
      }
    }
    printf("variant %d: OUT R longest gate %d, Sync %d, Add %d samples\n",
        variant, longest[0], longest[1], longest[2]);
    rings_synth.set_entries(NULL, NULL, NULL);
    CHECK(longest[1] >= 48 && longest[2] >= 48);
    CHECK(longest[0] > 0 && longest[0] < 48);
  }
}

// A Sync gate still held when a reverb character change or a Rings
// reconfigure pauses the codec does not finish after the resume (#581).
void TestPauseDropsHeldGate() {
  test_checker.Start("TestPauseDropsHeldGate");
  extern float& reverb_style_gain;
  // A reverb character change in each engine, then a Rings reconfigure.
  for (int variant = 0; variant < 5; ++variant) {
    const int engine = variant < 4 ? variant : 3;
    const bool reconfigure = variant == 4;
    const SynthEngine wanted = engine == 3 ? SYNTH_RINGS :
        (engine == 2 ? SYNTH_PLAITS : SYNTH_BEADS);
    Rig r(false, engine > 0);
    r.seed_patched = true;
    // Its probe would move FEEDBACK between Rings' zones.
    r.cv_patched[CV_ADC_CHANNEL_ASSIGN] = true;
    settings.set_synth(wanted);
    settings.mutable_state()->gate_output_mode = 1;
    settings.SaveState();
    r.Reboot(false);
    if (engine == 3) {
      rings_synth.set_entries(&HostInit, &HostConfigure, &HostRender);
      playable_synths = SynthMask(true, true, true);
      ui.set_playable_synths(playable_synths);
      playing_synth = EffectiveSynth(ui.synth(), playable_synths);
    }
    if (engine) {
      r.StartAutomatic();
      CHECK(synth_mode && playing_synth == wanted);
    }
    ui.seed_button_locked_ = true;
    settings.SetFeatureValue(FEATURE_SEED_LATCH, 2);
    SysTick_Handler();
    r.Settle();
    const uint32_t configured = configure_calls;
    if (reconfigure) {
      settings.SetFeatureValue(FEATURE_RINGS_POLYPHONY, 2);
    } else {
      settings.SetFeatureValue(FEATURE_REVERB, REVERB_PLATE);
      ui.LoadOptions();
    }
    // Single passes: RunMainLoop() would finish the fade itself.
    for (int i = 0; i < 400 && !transition.codec_fade_; ++i) {
      MainLoopStep();
      r.Block();
      SysTick_Handler();
    }
    CHECK(transition.codec_fade_ && !transition.faded_out());
    // Edges under 1 ms apart hold the gate through the fade.
    for (int i = 0; i < 96 && !transition.faded_out(); ++i) {
      // SEED arrives 10 blocks late: none sent in the last 11, so none is
      // still on its way at the pause.
      test_seed_input = (i & 1) &&
          reverb_style_gain > 11.5f * kReverbStyleFadeStep;
      r.Block();
    }
    test_seed_input = false;
    CHECK(transition.faded_out());
    const TriggerGenerator* generators[] = { &processor.trigger_generator_,
        &synth.trigger_generator_, &plaits_synth.trigger_generator_,
        &rings_synth.trigger_generator_ };
    CHECK(generators[engine]->hold_ > 0);
    MainLoopStep();
    CHECK(!transition.codec_fade_);
    CHECK(reconfigure ? configure_calls == configured + 1
        : transition.reverb_character() == REVERB_PLATE);
    bool left_over = false;
    for (int block = 0; block < 100; ++block) {
      r.Block();
      for (size_t i = 0; i < codec.block_size_; ++i) {
        left_over |= r.out[i].r != 0;
      }
    }
    CHECK(!left_over);
    rings_synth.set_entries(NULL, NULL, NULL);
  }
}

// A held gate is output, so it restarts the automatic start's idle timer for
// longer: by 1 ms at most (#581).
void TestHeldGateDelaysAutomaticStart() {
  test_checker.Start("TestHeldGateDelaysAutomaticStart");
  int latest = 0;
  int longest = 0;
  // The pulse at each block of a millisecond.
  for (int phase = 0; phase < 4; ++phase) {
    int fired[2];
    for (int held = 0; held < 2; ++held) {
      Rig r(false, true);
      r.seed_patched = true;
      settings.mutable_state()->gate_output_mode = 1;
      ui.seed_button_locked_ = true;
      settings.SetFeatureValue(FEATURE_SEED_LATCH, 2);
      SysTick_Handler();
      r.Settle();
      if (!held) {
        processor.trigger_generator_.min_gate_length_ = 1;
      }
      int onset = 0;
      int block = 0;
      for (; block < 41000 && !transition.codec_fade_; ++block) {
        test_seed_input = block == phase;
        r.Block();
        if (!onset && GateHigh(r)) {
          onset = block;
        }
        if (block % 4 == 3) {
          SysTick_Handler();
        }
        MainLoopStep();
      }
      CHECK(onset && transition.codec_fade_ && !synth_mode);
      fired[held] = block - 1;
      if (held) {
        longest = std::max(longest, fired[held] - onset);
      }
    }
    CHECK(fired[1] >= fired[0]);
    latest = std::max(latest, fired[1] - fired[0]);
  }
  printf("held gate: automatic start %d blocks after the unstretched one, "
      "%d after the gate rises\n", latest, longest);
  // Four blocks a millisecond: 10 s + 1 ms.
  CHECK(latest <= 4);
  CHECK(longest <= 40004);
}

// The delay latch fade is a profile choice; Off or omitted keeps stock.
void TestSeedLatchFadeProfile() {
  test_checker.Start("TestSeedLatchFadeProfile");
  Rig r(false, false);
  r.Settle();
  // The factory profile fades (#183).
  CHECK(settings.profile().entry(FEATURE_SEED_LATCH_FADE).state ==
      PROFILE_FIXED);
  const DelayController& delay = processor.delay_controller_;
  CHECK(delay.test_timing_fade());
  // A quality change turns it off until the next main loop pass.
  processor.Configure(Processor::MEDIA_CLEAN_TAPE, false);
  CHECK(!delay.test_timing_fade());
  r.Settle();
  CHECK(delay.test_timing_fade());
  // A profile can still switch at once, as stock.
  const uint8_t off[] = { FEATURE_SEED_LATCH_FADE, 0 };
  FixedFeaturesProfile(off, 1);
  r.Settle();
  processor.set_seed_latch_fade(true);
  MonitorStateChange();
  CHECK(!delay.test_timing_fade());
  // A reboot returns to the factory fade.
  r.Reboot(false);
  r.Settle();
  CHECK(delay.test_timing_fade());
}

void RunBlocks(Rig* r, int blocks) {
  while (blocks--) {
    r->Block();
  }
}

// Manual gain at power-on is a profile choice (#19); a saved gain wins.
void TestManualGainProfile() {
  test_checker.Start("TestManualGainProfile");
  Rig r(false, false);
  r.Settle();
  CHECK(settings.state().gain == 0);
  CHECK(gain_control.auto_gain_ && gain_control.gain_ > 1.5f);
  // A blank gain powers on at unity: 1 on the stock law.
  const uint8_t manual[] = { FEATURE_MANUAL_GAIN, 1 };
  BootWithProfile(&r, manual, 1);
  CHECK(settings.state().gain == 1);
  r.Settle();
  CHECK(!gain_control.auto_gain_);
  CHECK(fabsf(gain_control.gain_ - 1.0f) < 0.001f);
  // Holding [A] restarts automatic gain; the next power-on is manual again.
  r.HoldMedia(true);
  CHECK(settings.state().gain == 0);
  RunBlocks(&r, 4);
  CHECK(gain_control.auto_gain_);
  BootWithProfile(&r, manual, 1);
  CHECK(settings.state().gain == 1);
  // Saved gains win, including a saved unity under the factory profile.
  settings.mutable_state()->gain = 200;
  settings.SaveState();
  BootWithProfile(&r, manual, 1);
  CHECK(settings.state().gain == 200);
  settings.mutable_state()->gain = 1;
  settings.SaveState();
  r.Reboot(false);
  CHECK(settings.state().gain == 1);
  // With input attenuation, unity is the middle of its range.
  settings.mutable_state()->gain = 0;
  settings.SaveState();
  const uint8_t pairs[] = { FEATURE_MANUAL_GAIN, 1, FEATURE_ATTENUATION, 1 };
  BootWithProfile(&r, pairs, 2);
  CHECK(settings.state().gain == 128);
  r.Settle();
  CHECK(fabsf(gain_control.gain_ - 1.0f) < 0.001f);
  // The factory profile omits the entry: a blank gain is automatic.
  settings.mutable_state()->gain = 0;
  settings.SaveState();
  r.Reboot(false);
  CHECK(settings.state().gain == 0);
}

// Oliverb runs the codec at Parasites' 32 kHz whatever the quality; the
// quality keeps its input clipping (#420).
void TestOliverbRate() {
  test_checker.Start("TestOliverbRate");
  extern uint8_t active_processor_mode;
  const Processor::Media media[] = {
    Processor::MEDIA_DIGITAL,
    Processor::MEDIA_CLEAN_TAPE,
    Processor::MEDIA_VINTAGE_DIGITAL,
    Processor::MEDIA_DIRTY_TAPE,
  };
  const GainControl::SoftClippingMode clipping[] = {
    GainControl::SOFT_CLIPPING_MODE_OFF,
    GainControl::SOFT_CLIPPING_MODE_DYNAMIC,
    GainControl::SOFT_CLIPPING_MODE_OFF,
    GainControl::SOFT_CLIPPING_MODE_ON,
  };
  for (size_t i = 0; i < sizeof(media) / sizeof(media[0]); ++i) {
    Rig r(false, false);
    settings.mutable_state()->media = media[i];
    r.Settle();
    CHECK(processor.media() == media[i]);
    settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_OLIVERB);
    r.Settle();
    CHECK(active_processor_mode == PROCESSOR_OLIVERB);
    CHECK(codec.sample_rate_ == 32000 && codec.block_size_ == 8);
    CHECK(gain_control.soft_clipping_mode_ == clipping[i]);
    // Back in Granular the quality's own rate returns.
    settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_GRANULAR);
    r.Settle();
    CHECK(processor.media() == media[i]);
    CHECK(codec.sample_rate_ == int(processor.sample_rate()));
  }
}

// A fast SEED clock tracked up to Oliverb and stopped there fires no grain
// on the return to a compatible granular recording, and no synth resumes a
// clock either: every engine change passes through the silent hold (#491).
void TestOliverbEndsClockTracking() {
  test_checker.Start("TestOliverbEndsClockTracking");
  extern uint8_t active_processor_mode;
  Rig r(false, false);
  r.seed_patched = true;
  r.Settle();
  ui.seed_button_locked_ = true;
  settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_OLIVERB);
  r.Settle();
  CHECK(active_processor_mode == PROCESSOR_OLIVERB);
  TriggerGenerator& trigger = processor.trigger_generator_;
  TriggerGenerator* generators[] = { &trigger, &synth.trigger_generator_,
      &plaits_synth.trigger_generator_, &rings_synth.trigger_generator_ };
  for (int i = 0; i < 4; ++i) {
    generators[i]->audio_rate_ = generators[i]->accept_pulse_ = true;
  }
  trigger.elapsed_since_last_pulse_ = 0;
  settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_GRANULAR);
  for (int i = 0; i < 4000 && active_processor_mode != PROCESSOR_GRANULAR;
       ++i) {
    r.Tick(1, true);
  }
  CHECK(active_processor_mode == PROCESSOR_GRANULAR);
  CHECK(trigger.elapsed_since_last_pulse_ < 4 * trigger.audio_rate_interval_);
  for (int i = 0; i < 4; ++i) {
    CHECK(!generators[i]->audio_rate_ && !generators[i]->accept_pulse_);
  }
}

// Spectral's frozen reverb pauses in Oliverb. The return, which FREEZE holds,
// ends its fade, so neither the reverb send nor the muted FEEDBACK comes back.
void TestOliverbEndsFreezeFade() {
  test_checker.Start("TestOliverbEndsFreezeFade");
  extern uint8_t active_processor_mode;
  Rig r(false, false);
  PotsAdc::values_[POTS_ADC_CHANNEL_FEEDBACK] = 65535;
  settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_SPECTRAL);
  r.Settle();
  CHECK(processor.spectral());
  const SpectralProcessor& spectral = processor.spectral_processor_;
  // As just after FREEZE is released.
  processor.spectral_processor_.freeze_lp_ = 1.0f;
  r.Tick(100, true);
  CHECK(spectral.frozen_send_ > 0.5f);
  settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_OLIVERB);
  r.Settle();
  CHECK(active_processor_mode == PROCESSOR_OLIVERB);
  CHECK(spectral.freeze_lp_ > 0.5f && spectral.frozen_send_ > 0.5f);
  settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_SPECTRAL);
  for (int i = 0; i < 4000 && active_processor_mode != PROCESSOR_SPECTRAL;
       ++i) {
    r.Tick(1, true);
  }
  CHECK(active_processor_mode == PROCESSOR_SPECTRAL);
  // freeze_lp_ scales FEEDBACK down by (1 - freeze_lp_).
  CHECK(spectral.freeze_lp_ == 0.0f);
  CHECK(spectral.frozen_send_ == 0.0f);
  r.Settle();
  // REVERB is at zero: a decay above 0.3 is the frozen send.
  printf("Back from Oliverb: freeze %.3f, decay %.4f\n", spectral.freeze_lp_,
      processor.reverb_.reverb_time_);
  CHECK(fabsf(processor.reverb_.reverb_time_ - 0.3f) < 0.001f);
}

// A quality tap in Oliverb only changes input clipping: the tail plays on.
void RenderOliverbTail(bool tap, std::vector<int32_t>* tail) {
  Rig r(false, false);
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 65535;
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 50000;
  settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_OLIVERB);
  r.Settle();
  for (int i = 0; i < 4000; ++i) {
    r.audio = i % 2 ? 0x10000000 : -0x10000000;
    r.Block();
  }
  r.audio = 0;
  const int restarts = codec.restarts_;
  const int stops = codec.stops_;
  const uint8_t entry = settings.state().media;
  // Out to Dirty tape and back to the entry quality.
  for (int ms = 0; ms < 100; ++ms) {
    if (tap && ms == 0) {
      settings.mutable_state()->media = Processor::MEDIA_DIRTY_TAPE;
    }
    if (tap && ms == 50) {
      CHECK(gain_control.soft_clipping_mode_ ==
          GainControl::SOFT_CLIPPING_MODE_ON);
      settings.mutable_state()->media = entry;
    }
    RunMainLoop();
    for (int i = 0; i < 4; ++i) {
      r.Block();
      CHECK(!codec_transition_frames);
      for (size_t j = 0; j < codec.block_size_; ++j) {
        tail->push_back(r.out[j].l);
        tail->push_back(r.out[j].r);
      }
    }
    SysTick_Handler();
  }
  CHECK(codec.restarts_ == restarts && codec.stops_ == stops);
  CHECK(gain_control.soft_clipping_mode_ ==
      GainControl::SOFT_CLIPPING_MODE_OFF);
}

void TestGainClippingOffOnInit() {
  test_checker.Start("TestGainClippingOffOnInit");
  static GainControl control;
  control.Init(32000.0f, GainControl::SOFT_CLIPPING_MODE_ON, true);
  // Start at the settled manual gain for a setting of 255.
  const float gain = 40.0f;
  control.manual_gain_ = gain;
  const size_t size = 24;
  Codec::Frame in[size];
  FloatFrame out[size];
  for (size_t i = 0; i < size; ++i) {
    const int32_t sign = i % 2 ? -1 : 1;
    in[i].l = sign * 0x04000000;
    in[i].r = -sign * 0x02000000;
  }
  control.Process(true, 255, false, false, in, out, size);
  CHECK(control.soft_clipping_amount_ > 0.99f);
  control.set_soft_clipping_mode(GainControl::SOFT_CLIPPING_MODE_OFF);
  CHECK(control.ramp_out_);

  control.Init(48000.0f, GainControl::SOFT_CLIPPING_MODE_OFF, false);
  CHECK(!control.ramp_out_ && control.soft_clipping_amount_ == 0.0f);
  control.Process(true, 255, false, false, in, out, size);
  for (size_t i = 0; i < size; ++i) {
    float l = static_cast<float>(in[i].l) / 2147483648.0f * gain;
    float r = static_cast<float>(in[i].r) / 2147483648.0f * gain;
    CONSTRAIN(l, -1.0f, 1.0f);
    CONSTRAIN(r, -1.0f, 1.0f);
    CHECK(out[i].l == l);
    CHECK(out[i].r == r);
  }
}

// A quality tap with live input and manual gain ramps the clipping change.
void TestOliverbQualityTapLive() {
  test_checker.Start("TestOliverbQualityTapLive");
  Rig r(false, false);
  settings.mutable_state()->gain = 255;
  settings.mutable_state()->media = Processor::MEDIA_DIRTY_TAPE;
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 0;
  settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_OLIVERB);
  r.audio = 0x60000000;
  r.Settle();
  CHECK(!gain_control.auto_gain_);
  const Processor::Media media[] = {
    Processor::MEDIA_DIGITAL, Processor::MEDIA_DIRTY_TAPE };
  for (int tap = 0; tap < 2; ++tap) {
    std::vector<int32_t> trace;
    for (int ms = 0; ms < 20; ++ms) {
      if (ms == 1) {
        settings.mutable_state()->media = media[tap];
      }
      RunMainLoop();
      if (ms == 1 && tap == 0) {
        CHECK(gain_control.ramp_out_);
      }
      for (int i = 0; i < 4; ++i) {
        r.Block();
        CHECK(!gain_control.ramp_out_);
        for (size_t j = 0; j < codec.block_size_; ++j) {
          trace.push_back(r.out[j].l);
        }
      }
      SysTick_Handler();
    }
    // The clipping change moves the dry level; no sample may jump it at once.
    int64_t step = 0;
    for (size_t i = 1; i < trace.size(); ++i) {
      step = std::max(step, std::abs(int64_t(trace[i]) - trace[i - 1]));
    }
    const int64_t span = int64_t(
        *std::max_element(trace.begin(), trace.end())) -
        *std::min_element(trace.begin(), trace.end());
    CHECK(span > 0x8000000 && step < span / 4);
  }
}

void TestOliverbQualityKeepsTail() {
  test_checker.Start("TestOliverbQualityKeepsTail");
  std::vector<int32_t> steady;
  std::vector<int32_t> tapped;
  RenderOliverbTail(false, &steady);
  RenderOliverbTail(true, &tapped);
  bool audible = false;
  for (size_t i = 0; i < steady.size(); ++i) {
    audible = audible || steady[i];
  }
  CHECK(audible);
  CHECK(tapped == steady);
}

// Attack sensitivity is a profile choice (#58); Off is the Beta 2 threshold.
void TestAttackSensitivityProfile() {
  test_checker.Start("TestAttackSensitivityProfile");
  Rig r(false, false);
  r.Settle();
  settings.set_attack_mode(ATTACK_MODE_SNAP);
  settings.SaveState();
  r.Reboot(false);
  CHECK(ui.attack_threshold() == kAttackThreshold);
  r.Settle();
  CHECK(processor.attack_input_.mode() == ATTACK_MODE_SNAP);
  CHECK(processor.attack_input_.threshold_ == kAttackThreshold);
  const float thresholds[] = { 1.5f, 2.0f, 1.3f };
  for (uint8_t value = 0; value < 3; ++value) {
    const uint8_t pair[] = { FEATURE_ATTACK_SENSITIVITY, value };
    BootWithProfile(&r, pair, 1);
    CHECK(settings.attack_mode() == ATTACK_MODE_SNAP);
    r.Settle();
    CHECK(processor.attack_input_.threshold_ == thresholds[value]);
  }
}

int CountGrainBlocks(Rig* r, int blocks) {
  DelayGranularPlayer& player = processor.processor_digital_.granular_player_;
  int count = 0;
  while (blocks--) {
    r->Block();
    count += player.grain_interval_ <= int(codec.block_size_);
  }
  return count;
}

// A hit of four loud blocks, then 300 ms back at the quiet level: the
// blocks where grains start, and whether the hit lit the SEED LED.
int Hit(Rig* r, int* first, bool* led) {
  r->audio = 0x10000000;
  *first = CountGrainBlocks(r, 1);
  *led = ui.seed_led_state_;
  int count = *first + CountGrainBlocks(r, 3);
  r->audio = 0x1000000;
  return count + CountGrainBlocks(r, 1200);
}

// SEED-unpatched snap/trigger hits add grains only in granular mode (#290,
// #294), frozen or not; they never clock synths or delay.
void TestAttackTriggers() {
  test_checker.Start("TestAttackTriggers");
  Rig r(false, false);
  settings.set_attack_mode(ATTACK_MODE_SNAP_AND_TRIGGER);
  settings.SaveState();
  // The delay SEED latch fade makes the delay report which timing it uses.
  const uint8_t fade[] = { FEATURE_SEED_LATCH_FADE, 1 };
  BootWithProfile(&r, fade, 1);
  r.audio = 0x1000000;
  r.Settle();
  CHECK(ui.seed_button_locked());
  CHECK(processor.attack_input_.mode() == ATTACK_MODE_SNAP_AND_TRIGGER);
  const AttackDetector& detector = processor.processor_digital_.attacks_;
  for (int frozen = 0; frozen < 2; ++frozen) {
    ui.set_freeze_button_state(frozen);
    const uint32_t marks = detector.count_;
    // DENSITY at noon plays nothing but the hits.
    PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 32768;
    r.Tick(300, true);
    CHECK(CountGrainBlocks(&r, 800) == 0);
    for (int hit = 0; hit < 3; ++hit) {
      int first;
      bool led;
      CHECK(Hit(&r, &first, &led) == 1);
      CHECK(first == 1 && led);
    }
    // On the periodic side the clock runs on, and each hit adds a grain.
    PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 8000;
    r.Tick(300, true);
    CHECK(CountGrainBlocks(&r, 1200) > 3);
    for (int hit = 0; hit < 3; ++hit) {
      int first;
      bool led;
      CHECK(Hit(&r, &first, &led) > 3);
      CHECK(first == 1);
    }
    // Frozen hits start grains but leave no marks.
    CHECK(frozen ? detector.count_ == marks : detector.count_ > marks);
  }
  // The options path adds them too.
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 32768;
  processor.set_gentle_mix(true);
  r.Tick(300, true);
  for (int hit = 0; hit < 3; ++hit) {
    int first;
    bool led;
    CHECK(Hit(&r, &first, &led) == 1);
    CHECK(first == 1);
  }
  processor.set_gentle_mix(false);
  // A hit while frozen starts one grain; releasing FREEZE on the louder
  // input starts none, and freezing again none either.
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 32768;
  r.Tick(300, true);
  CHECK(CountGrainBlocks(&r, 1200) == 0);
  r.audio = 0x10000000;
  CHECK(CountGrainBlocks(&r, 1200) == 1);
  ui.set_freeze_button_state(false);
  CHECK(CountGrainBlocks(&r, 1200) == 0);
  ui.set_freeze_button_state(true);
  CHECK(CountGrainBlocks(&r, 1200) == 0);
  ui.set_freeze_button_state(false);
  r.audio = 0x1000000;
  r.Tick(300, true);
  // Delay mode keeps its knob timing, and plays no hits.
  PotsAdc::values_[POTS_ADC_CHANNEL_SIZE] = 65535;
  r.Tick(2000, true);
  CHECK(processor.delay_active());
  for (int hit = 0; hit < 3; ++hit) {
    int first;
    bool led;
    Hit(&r, &first, &led);
    CHECK(!led);
    CHECK(!processor.delay_controller_.test_synchronized());
  }
  PotsAdc::values_[POTS_ADC_CHANNEL_SIZE] = 32768;
  // The wavetable synth plays its grains, and Plaits is silent at noon.
  for (int plaits = 0; plaits < 2; ++plaits) {
    Rig s(false, true);
    settings.set_attack_mode(ATTACK_MODE_SNAP_AND_TRIGGER);
    settings.set_synth(plaits);
    settings.SaveState();
    s.Reboot(false);
    PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = plaits ? 32768 : 16000;
    s.StartAutomatic();
    CHECK(synth_mode);
    if (plaits) {
      RunBlocks(&s, 100);
      const int voice = plaits_synth.active_voice_;
      // Hits on an input patched while FREEZE keeps the synth playing.
      ui.set_freeze_button_state(true);
      s.left = s.right = true;
      s.audio = 0x1000000;
      s.Tick(300, true);
      for (int hit = 0; hit < 3; ++hit) {
        s.audio = 0x10000000;
        RunBlocks(&s, 4);
        s.audio = 0x1000000;
        RunBlocks(&s, 1200);
        CHECK(synth_mode && plaits_synth.active_voice_ == voice);
      }
      ui.set_freeze_button_state(false);
    } else {
      WavetableGranularPlayer& player = synth.wavetable_granular_player_;
      int grains = 0;
      for (int i = 0; i < 4000; ++i) {
        s.Block();
        grains += player.grain_interval_ <= int(codec.block_size_);
      }
      CHECK(grains > 3);
    }
  }
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 32768;
}

// Snap keeps ageing its reference while frozen: a hit just after a thaw, no
// louder than the level before FREEZE, is marked (#471).
void TestSnapAfterThaw() {
  test_checker.Start("TestSnapAfterThaw");
  Rig r(false, false);
  settings.set_attack_mode(ATTACK_MODE_SNAP);
  settings.SaveState();
  r.Reboot(false);
  r.audio = 0x10000000;
  r.Settle();
  CHECK(processor.attack_input_.mode() == ATTACK_MODE_SNAP);
  const AttackDetector& detector = processor.processor_digital_.attacks_;
  ui.set_freeze_button_state(true);
  r.Tick(20, true);
  r.audio = 0x1000000;
  r.Tick(1000, true);
  const uint32_t frozen_marks = detector.count_;
  ui.set_freeze_button_state(false);
  RunBlocks(&r, 8);
  CHECK(detector.count_ == frozen_marks);
  r.audio = 0x10000000;
  RunBlocks(&r, 4);
  CHECK(detector.count_ > frozen_marks);
  r.audio = 0x1000000;
  r.Settle();
}

// With SEED patched, a hit adds a grain whatever the latch does with the
// cable, and never reaches the cable's divider or Ignore.
void TestAttackTriggersPatched() {
  test_checker.Start("TestAttackTriggersPatched");
  Rig r(false, false);
  settings.set_attack_mode(ATTACK_MODE_SNAP_AND_TRIGGER);
  settings.SaveState();
  r.Reboot(false);
  r.seed_patched = true;
  r.audio = 0x1000000;
  r.Settle();
  ui.seed_button_locked_ = true;
  for (int mode = 0; mode < 4; ++mode) {
    settings.SetFeatureValue(FEATURE_SEED_LATCH, mode);
    r.Tick(300, true);
    CHECK(seed_latch_mode == mode);
    const int pulses = processor.trigger_generator_.pulse_count_;
    for (int hit = 0; hit < 3; ++hit) {
      int first;
      bool led;
      CHECK(Hit(&r, &first, &led) == 1);
      CHECK(first == 1 && led);
    }
    CHECK(processor.trigger_generator_.pulse_count_ == pulses);
  }
  settings.SetFeatureValue(FEATURE_SEED_LATCH, 0);
}

// SEED can start unlatched (#41): grains wait for SEED, the latch modes
// apply once latched, and a delay latch fade does not fade at power-on.
void TestSeedStartProfile() {
  test_checker.Start("TestSeedStartProfile");
  Rig r(false, false);
  r.Settle();
  CHECK(ui.seed_button_locked());
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 65535;
  r.Tick(50, true);
  CHECK(CountGrainBlocks(&r, 2000) > 10);
  const uint8_t unlatched[] = { FEATURE_SEED_START, 1 };
  BootWithProfile(&r, unlatched, 1);
  CHECK(!ui.seed_button_locked());
  r.Settle();
  CHECK(CountGrainBlocks(&r, 2000) == 0);
  // A SEED gate still starts grains; Ignore applies only once latched.
  settings.SetFeatureValue(FEATURE_SEED_LATCH, 1);
  r.seed_patched = true;
  r.Tick(600, true);
  test_seed_input = true;
  CHECK(CountGrainBlocks(&r, 200) > 0);
  CHECK(ui.seed_led_state_);
  test_seed_input = false;
  ui.seed_button_locked_ = true;
  MonitorStateChange();
  r.Tick(50, true);
  test_seed_input = true;
  RunBlocks(&r, 30);
  CHECK(!ui.seed_led_state_);
  test_seed_input = false;
  // With the delay fade, delay mode starts in tapped timing at full level,
  // as after the processor's power-on configuration.
  const uint8_t pairs[] = {
    FEATURE_SEED_START, 1, FEATURE_SEED_LATCH_FADE, 1
  };
  r.seed_patched = false;
  FixedFeaturesProfile(pairs, 2);
  CHECK(!ui.seed_button_locked());
  PotsAdc::values_[POTS_ADC_CHANNEL_SIZE] = 65535;
  r.Tick(2000, true);
  CHECK(processor.delay_active());
  processor.Configure(Processor::Media(settings.state().media), false);
  MonitorStateChange();
  const DelayController& delay = processor.delay_controller_;
  for (int i = 0; i < 200; ++i) {
    r.Block();
    CHECK(delay.test_timing_change_gain() >= 1.0f);
  }
  CHECK(delay.test_timing_fade() && delay.test_synchronized());
  CHECK(delay.test_timing_change_gain() == 1.0f);
  PotsAdc::values_[POTS_ADC_CHANNEL_SIZE] = 32768;
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 32768;
  // The factory profile omits the entry: SEED starts latched.
  r.Reboot(false);
  CHECK(ui.seed_button_locked());
}

// The smooth PITCH law is a profile choice (#43), set before the codec can
// start; it has no notch cue and leaves the PITCH CV alone.
void TestPitchLawProfile() {
  test_checker.Start("TestPitchLawProfile");
  Rig r(false, false);
  r.cv_patched[CV_ADC_CHANNEL_PITCH] = true;
  r.cv[CV_ADC_CHANNEL_PITCH] = 26214;
  r.Settle();
  // Inside the first plateau above noon.
  PotsAdc::values_[POTS_ADC_CHANNEL_PITCH] = 33300;
  settings.SetFeatureValue(FEATURE_PITCH_NOTCH, 1);
  r.Tick(100, true);
  const float cv = cv_reader.cv(CV_ADC_CHANNEL_PITCH);
  CHECK(cv_reader.pot(POTS_ADC_CHANNEL_PITCH) == 0.0f);
  CHECK(ui.pitch_on_notch_);
  const uint8_t pairs[] = { FEATURE_PITCH_LAW, 1, FEATURE_PITCH_NOTCH, 1 };
  BootWithProfile(&r, pairs, 2);
  CHECK(cv_reader.pot_channel_[POTS_ADC_CHANNEL_PITCH].law() ==
      PotChannel::LAW_DETUNE_SMOOTH);
  r.Settle();
  r.Tick(100, true);
  CHECK(cv_reader.pot(POTS_ADC_CHANNEL_PITCH) > 0.05f);
  CHECK(!ui.pitch_on_notch_);
  CHECK(cv_reader.cv(CV_ADC_CHANNEL_PITCH) == cv);
  // The factory profile omits the entry: the notches return.
  r.Reboot(false);
  CHECK(cv_reader.pot_channel_[POTS_ADC_CHANNEL_PITCH].law() ==
      PotChannel::LAW_DETUNE);
  r.Settle();
  r.Tick(100, true);
  CHECK(cv_reader.pot(POTS_ADC_CHANNEL_PITCH) == 0.0f);
}

// Installs the factory profile with the Plaits bank starting elsewhere.
void FlashPlaitsBankProfile(uint8_t bank) {
  uint8_t block[kProfileSize];
  BuildProfile(block, NULL, 0);
  uint8_t* entry = block + 16;
  while (entry[0] != FEATURE_PLAITS_BANK) {
    entry += 6;
  }
  entry[2] = bank;
  const size_t bytes = 6 * block[5];
  const uint32_t crc = Profile::Crc32(block, 16 + bytes);
  for (size_t i = 0; i < 4; ++i) {
    block[16 + bytes + i] = crc >> (8 * i);
  }
  FlashProfile(block);
}

// Powers on and waits for the synth to start.
void StartPlaits(Rig* r) {
  r->Reboot(false);
  r->Settle();
  r->Advance(10001);
  r->Settle();
}

// The model a SEED press plays with FEEDBACK at this pot value.
int PlaitsModel(Rig* r, uint16_t feedback) {
  PotsAdc::values_[POTS_ADC_CHANNEL_FEEDBACK] = feedback;
  r->Tick(50, true);
  // Twice: SEED is latched at power-on, and the first press releases it.
  for (int press = 0; press < 2; ++press) {
    test_down[SWITCH_SEED] = true;
    r->Tick(50, true);
    test_down[SWITCH_SEED] = false;
    r->Tick(50, true);
  }
  CHECK(synth_mode);
  return plaits_synth.patch_[plaits_synth.active_voice_].model;
}

// Whether half a second of output stays below -100 dBFS.
bool Silent(Rig* r) {
  bool silent = true;
  for (int ms = 0; ms < 500; ++ms) {
    // As Rig::Tick, checking all four callbacks.
    RunMainLoop();
    for (int block = 0; block < 4; ++block) {
      r->Block();
      for (size_t i = 0; i < codec.block_size_; ++i) {
        silent = silent && fabs(double(r->out[i].l)) < 21475.0 &&
            fabs(double(r->out[i].r)) < 21475.0;
      }
    }
    SysTick_Handler();
  }
  return silent;
}

// Plaits banks (#190): a blank sector plays green; [A]+FREEZE steps red,
// yellow, green, keeps FREEZE, survives power cycles; profiles pick the start.
void TestPlaitsBankProfile() {
  test_checker.Start("TestPlaitsBankProfile");
  Rig r(false, true);
  // ASSIGN CV at 0 V: the host probe would otherwise modulate FEEDBACK.
  r.cv_patched[CV_ADC_CHANNEL_ASSIGN] = true;
  settings.set_synth(SYNTH_PLAITS);
  settings.SaveState();
  StartPlaits(&r);
  // DENSITY at noon with SEED latched plays nothing, nor does the first press,
  // which only releases the latch.
  const int idle_voice = plaits_synth.active_voice_;
  CHECK(Silent(&r));
  test_down[SWITCH_SEED] = true;
  CHECK(Silent(&r));
  test_down[SWITCH_SEED] = false;
  CHECK(Silent(&r));
  CHECK(synth_mode && plaits_synth.active_voice_ == idle_voice);
  CHECK(PlaitsModel(&r, 65535) == 15);
  CHECK(PlaitsModel(&r, 0) == 8);
  test_down[SWITCH_FREEZE] = true;
  r.Tick(10, true);
  test_down[SWITCH_FREEZE] = false;
  r.Tick(10, true);
  CHECK(ui.freeze_button_state());
  const int last[] = { 23, 7, 15, 23 };
  for (int step = 0; step < 4; ++step) {
    test_down[SWITCH_MEDIA] = true;
    r.Tick(10, true);
    test_down[SWITCH_FREEZE] = true;
    r.Tick(10, true);
    test_down[SWITCH_FREEZE] = test_down[SWITCH_MEDIA] = false;
    r.Tick(10, true);
    CHECK(settings.FeatureValue(FEATURE_PLAITS_BANK) == (step + 1) % 3);
    CHECK(ui.freeze_button_state() && !ui.trim_flag());
    CHECK(PlaitsModel(&r, 65535) == last[step]);
    CHECK(PlaitsModel(&r, 0) == last[step] - 7);
  }
  // Saved: red returns after a power cycle.
  StartPlaits(&r);
  CHECK(settings.FeatureValue(FEATURE_PLAITS_BANK) == 1);
  CHECK(PlaitsModel(&r, 65535) == 23);
  // A profile's starting bank applies to a blank or stock sector.
  FlashPlaitsBankProfile(2);
  Rig blank(false, true);
  blank.cv_patched[CV_ADC_CHANNEL_ASSIGN] = true;
  settings.set_synth(SYNTH_PLAITS);
  settings.SaveState();
  StartPlaits(&blank);
  CHECK(settings.FeatureValue(FEATURE_PLAITS_BANK) == 2);
  CHECK(PlaitsModel(&blank, 65535) == 7);
  FlashProfile(factory_profile);
}

// Output hash over one second, with DRY/WET at 9 o'clock and REVERB up.
uint64_t MixOptionsHash(Rig* r) {
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 13107;
  PotsAdc::values_[POTS_ADC_CHANNEL_REVERB] = 52000;
  uint64_t hash = 14695981039346656037ull;
  for (int ms = 0; ms < 1000; ++ms) {
    r->audio = int32_t(4.0e8f * sinf(float(ms) * 0.7f));
    r->Tick(1, true);
    for (size_t i = 0; i < codec.block_size_; ++i) {
      hash = (hash ^ uint32_t(r->out[i].l)) * 1099511628211ull;
      hash = (hash ^ uint32_t(r->out[i].r)) * 1099511628211ull;
    }
  }
  return hash;
}

// Mix law and Reverb input are power-on profile choices (#21, #20); they
// change the granular mix only, never either synth.
void TestMixOptionsProfile() {
  test_checker.Start("TestMixOptionsProfile");
  const uint8_t both[] = { FEATURE_MIX_LAW, 1, FEATURE_REVERB_INPUT, 1 };
  uint64_t hashes[3][2];
  for (int engine = 0; engine < 3; ++engine) {
    for (int on = 0; on < 2; ++on) {
      Rig r(false, engine > 0);
      settings.set_synth(engine == 2);
      settings.SaveState();
      if (on) {
        BootWithProfile(&r, both, 2);
        CHECK(processor.options_ == (Processor::OPTION_FLAG_GENTLE_MIX |
            Processor::OPTION_FLAG_REVERB_ON_GRAINS));
      } else {
        r.Reboot(false);
        CHECK(processor.options_ == 0);
      }
      Random::Seed(1);
      if (engine) {
        r.StartAutomatic();
        CHECK(synth_mode);
      } else {
        r.Settle();
      }
      hashes[engine][on] = MixOptionsHash(&r);
      CHECK(synth_mode == (engine > 0));
    }
  }
  CHECK(hashes[0][0] != hashes[0][1]);
  CHECK(hashes[1][0] == hashes[1][1]);
  CHECK(hashes[2][0] == hashes[2][1]);
  // Each choice sets its own path, and TIME scan from the main loop keeps it.
  Rig r(false, false);
  const uint8_t law[] = { FEATURE_MIX_LAW, 1 };
  BootWithProfile(&r, law, 1);
  r.Settle();
  CHECK(processor.options_ == Processor::OPTION_FLAG_GENTLE_MIX);
  const uint8_t input[] = { FEATURE_REVERB_INPUT, 1 };
  BootWithProfile(&r, input, 1);
  settings.SetFeatureValue(FEATURE_TIME_SCAN, 1);
  r.Settle();
  CHECK(processor.options_ == (Processor::OPTION_FLAG_REVERB_ON_GRAINS |
      Processor::OPTION_FLAG_TIME_SCAN));
  settings.SetFeatureValue(FEATURE_TIME_SCAN, 0);
  r.Settle();
  CHECK(processor.options_ == Processor::OPTION_FLAG_REVERB_ON_GRAINS);
  // The factory profile omits both entries.
  r.Reboot(false);
  CHECK(processor.options_ == 0);
}

// Bloom's onsets change its tank feedback: Full wet leaves what drives them.
void TestReverbFullWetBloomDecay() {
  test_checker.Start("TestReverbFullWetBloomDecay");
  // The granular engine, plain and with a mix option, and the three synths.
  for (int scenario = 0; scenario < 5; ++scenario) {
    const int engine = scenario < 4 ? scenario : 0;
    uint64_t traces[2];
    for (int full = 0; full < 2; ++full) {
      Rig r(false, engine > 0);
      settings.set_synth(engine > 0);
      settings.SaveState();
      const uint8_t pairs[] = {
        FEATURE_REVERB, REVERB_BLOOM,
        FEATURE_REVERB_FULL_WET, uint8_t(full),
        uint8_t(engine ? FEATURE_SYNTH : FEATURE_MIX_LAW),
        uint8_t(engine ? engine - 1 : scenario == 4)
      };
      BootWithProfile(&r, pairs, 3);
      CHECK(!settings.profile_locked());
      Random::Seed(1);
      if (engine) {
        // DENSITY at noon would play nothing.
        PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 16000;
        r.StartAutomatic();
      } else {
        r.Settle();
      }
      PotsAdc::values_[POTS_ADC_CHANNEL_REVERB] = 52000;
      uint64_t hash = 14695981039346656037ull;
      float heard = 0.0f;
      for (int ms = 0; ms < 1000; ++ms) {
        r.audio = (ms / 200) & 1
            ? int32_t(4.0e8f * sinf(float(ms) * 0.7f)) : 0;
        r.Tick(1, true);
        const Reverb::CharacterState* states[] = {
          &processor.reverb_character_, &synth.reverb_character_,
          &plaits_synth.reverb_character_, &rings_synth.reverb_character_
        };
        for (int i = 0; i < 4; ++i) {
          uint32_t words[3];
          memcpy(&words[0], &states[i]->peak, 4);
          memcpy(&words[1], &states[i]->baseline, 4);
          memcpy(&words[2], &states[i]->density, 4);
          for (int j = 0; j < 3; ++j) {
            hash = (hash ^ words[j]) * 1099511628211ull;
          }
          heard = std::max(heard, states[i]->peak);
        }
      }
      CHECK(heard > 0.001f);
      traces[full] = hash;
    }
    CHECK(traces[0] == traces[1]);
  }
  Reverb::set_full_wet(false);
}

// Full wet is a power-on profile choice (#38) for the granular engine and
// the synths. Omitted and Stock sound the same.
void TestReverbFullWetProfile() {
  test_checker.Start("TestReverbFullWetProfile");
  for (int engine = 0; engine < 3; ++engine) {
    uint64_t hashes[3];
    for (int choice = 0; choice < 3; ++choice) {
      Rig r(false, engine > 0);
      settings.set_synth(engine == 2);
      settings.SaveState();
      if (choice) {
        const uint8_t pair[] = {
          FEATURE_REVERB_FULL_WET, uint8_t(choice - 1)
        };
        BootWithProfile(&r, pair, 1);
      } else {
        r.Reboot(false);
      }
      CHECK(!settings.profile_locked());
      CHECK(Reverb::full_wet_ == (choice == 2));
      Random::Seed(1);
      if (engine) {
        // DENSITY at noon would play nothing.
        PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 16000;
        r.StartAutomatic();
        CHECK(synth_mode);
      } else {
        r.Settle();
      }
      hashes[choice] = MixOptionsHash(&r);
    }
    CHECK(hashes[0] == hashes[1]);
    CHECK(hashes[0] != hashes[2]);
  }
  Reverb::set_full_wet(false);
}

std::vector<int32_t> FullWetOutput(ProcessorMode mode, bool full_wet) {
  extern uint8_t active_processor_mode;
  stmlib::Random::Seed(1);
  Rig r(false, false);
  Reverb::set_full_wet(full_wet);
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 32768;
  PotsAdc::values_[POTS_ADC_CHANNEL_REVERB] = 65535;
  settings.SetFeatureValue(FEATURE_PROCESSOR, mode);
  r.Settle();
  r.Tick(1400, true);  // Past the fade into the other processor.
  CHECK(active_processor_mode == mode);
  std::vector<int32_t> output;
  bool sounding = false;
  for (int ms = 0; ms < 2000; ++ms) {
    r.audio = ms / 3 % 2 ? 0x10000000 : -0x10000000;
    r.Tick(1, true);
    for (size_t i = 0; i < codec.block_size_; ++i) {
      output.push_back(r.out[i].l);
      output.push_back(r.out[i].r);
      sounding = sounding || r.out[i].l != 0;
    }
  }
  CHECK(sounding);
  Reverb::set_full_wet(false);
  return output;
}

// Oliverb and Abyss bypass the shared reverb mix.
void TestReverbFullWetExclusions() {
  test_checker.Start("TestReverbFullWetExclusions");
  // Control: the same run does differ in the granular processor.
  CHECK(FullWetOutput(PROCESSOR_GRANULAR, false) !=
      FullWetOutput(PROCESSOR_GRANULAR, true));
  CHECK(FullWetOutput(PROCESSOR_OLIVERB, false) ==
      FullWetOutput(PROCESSOR_OLIVERB, true));
  CHECK(FullWetOutput(PROCESSOR_ABYSS, false) ==
      FullWetOutput(PROCESSOR_ABYSS, true));
}

void TestSendMixProfile() {
  test_checker.Start("TestSendMixProfile");
  Rig r(false, false);
  const uint8_t send[] = { FEATURE_MIX_LAW, 2 };
  BootWithProfile(&r, send, 1);
  r.Settle();
  CHECK(processor.options_ == Processor::OPTION_FLAG_SEND_MIX);
  CHECK(!(processor.options_ & Processor::OPTION_FLAG_GENTLE_MIX));
  r.Reboot(false);
  r.Settle();
  CHECK(processor.options_ == 0);
}

void TestOutputDivisionProfile() {
  test_checker.Start("TestOutputDivisionProfile");
  Rig r(false, false);
  for (int value = 0; value < 5; ++value) {
    const uint8_t division[] = { FEATURE_OUTPUT_DIVISION, uint8_t(value) };
    BootWithProfile(&r, division, 1);
    r.Settle();
    CHECK(processor.output_division_ == (1 << value));
    CHECK(bool(processor.options_ & Processor::OPTION_FLAG_OUTPUT_DIVISION)
        == (value != 0));
  }
  r.Reboot(false);
  r.Settle();
  CHECK(processor.output_division_ == 1);
  CHECK(processor.options_ == 0);
}

// Grain stealing is a power-on profile choice (#237): 0, the default, resorts
// the grains from 5 ms as in 2021/2024; 1 keeps the 2026 source's 25 ms.
void TestGrainStealingProfile() {
  test_checker.Start("TestGrainStealingProfile");
  const uint8_t stealing_2026[] = { FEATURE_GRAIN_STEALING, 1 };
  const uint8_t stealing_2024[] = { FEATURE_GRAIN_STEALING, 0 };
  const uint8_t beta3[] = { FEATURE_REVERB_INPUT, 1 };
  // Factory profile, explicit 2021/2024, a profile without ID 34, then 2026.
  for (int boot = 0; boot < 4; ++boot) {
    Rig r(false, false);
    if (boot == 0) {
      r.Reboot(false);
    } else {
      BootWithProfile(&r, boot == 1 ? stealing_2024 :
          (boot == 2 ? beta3 : stealing_2026), 1);
    }
    const int value = boot == 3;
    const int scale = value ? 5 : 1;
    CHECK(processor.processor_digital_.granular_player_.
        simple_scheduler_threshold_ == 240 * scale);
    CHECK(processor.processor_vintage_digital_.granular_player_.
        simple_scheduler_threshold_ == 160 * scale);
    CHECK(processor.processor_clean_tape_.granular_player_.
        simple_scheduler_threshold_ == 120 * scale);
    CHECK(processor.processor_dirty_tape_.granular_player_.
        simple_scheduler_threshold_ == 120 * scale);
    CHECK(synth.wavetable_granular_player_.
        simple_scheduler_threshold_ == 240 * scale);
    CHECK(settings.FeatureValue(FEATURE_GRAIN_STEALING) == value);
  }
  // Nothing is saved: after play and a save, the factory profile is 2021/2024.
  Rig r(false, false);
  BootWithProfile(&r, stealing_2026, 1);
  r.Settle();
  CHECK(processor.processor_digital_.granular_player_.
      simple_scheduler_threshold_ == 1200);
  settings.SavePersistentData();
  settings.SaveState();
  r.Reboot(false);
  CHECK(settings.FeatureValue(FEATURE_GRAIN_STEALING) == 0);
  CHECK(processor.processor_digital_.granular_player_.
      simple_scheduler_threshold_ == 240);
}

// Delay feedback and Delay time are power-on profile choices (#10, #30);
// granular playback and both synths are unchanged.
void TestDelayOptionsProfile() {
  test_checker.Start("TestDelayOptionsProfile");
  const uint8_t both[] = {
    FEATURE_UNITY_FEEDBACK, 1, FEATURE_DELAY_CROSSFADE, 1
  };
  for (int engine = 0; engine < 3; ++engine) {
    uint64_t hashes[2];
    for (int on = 0; on < 2; ++on) {
      Rig r(false, engine > 0);
      settings.set_synth(engine == 2);
      settings.SaveState();
      if (on) {
        BootWithProfile(&r, both, 2);
        CHECK(processor.options_ == (Processor::OPTION_FLAG_UNITY_FEEDBACK |
            Processor::OPTION_FLAG_DELAY_CROSSFADE));
      } else {
        r.Reboot(false);
        CHECK(processor.options_ == 0);
      }
      Random::Seed(1);
      if (engine) {
        r.StartAutomatic();
        CHECK(synth_mode);
      } else {
        r.Settle();
      }
      hashes[on] = MixOptionsHash(&r);
    }
    CHECK(hashes[0] == hashes[1]);
  }
  Rig r(false, false);
  const uint8_t unity[] = { FEATURE_UNITY_FEEDBACK, 1 };
  BootWithProfile(&r, unity, 1);
  r.Settle();
  CHECK(processor.options_ == Processor::OPTION_FLAG_UNITY_FEEDBACK);
  const uint8_t crossfade[] = { FEATURE_DELAY_CROSSFADE, 1 };
  BootWithProfile(&r, crossfade, 1);
  r.Settle();
  CHECK(processor.options_ == Processor::OPTION_FLAG_DELAY_CROSSFADE);
  // The factory profile omits both entries.
  r.Reboot(false);
  CHECK(processor.options_ == 0);
}

// The resonator's energy: the first batch's filter state.
float ResonatorEnergy() {
  float energy = 0.0f;
  for (int i = 0; i < plaits::kModeBatchSize; ++i) {
    energy += fabsf(processor.resonator_.odd_[0].state_1_[i]);
    energy += fabsf(processor.resonator_.even_[0].state_1_[i]);
  }
  return energy;
}

// The resonator is a power-on profile choice; both synths are unchanged.
void TestResonatorProfile() {
  test_checker.Start("TestResonatorProfile");
  const uint16_t expected[] = {
    0,
    Processor::OPTION_FLAG_RESONATOR_GRAINS,
    Processor::OPTION_FLAG_RESONATOR_INPUT,
    Processor::OPTION_FLAG_RESONATOR_GRAINS |
        Processor::OPTION_FLAG_RESONATOR_INPUT,
    Processor::OPTION_FLAG_RESONATOR_GRAINS |
        Processor::OPTION_FLAG_RESONATOR_CHORD
  };
  for (int engine = 0; engine < 3; ++engine) {
    uint64_t hashes[5];
    for (int placement = 0; placement < 5; ++placement) {
      Rig r(false, engine > 0);
      settings.set_synth(engine == 2);
      settings.SaveState();
      if (placement) {
        const uint8_t entry[] = { FEATURE_RESONATOR, uint8_t(placement) };
        BootWithProfile(&r, entry, 1);
      } else {
        r.Reboot(false);
      }
      CHECK(processor.options_ == expected[placement]);
      Random::Seed(1);
      if (engine) {
        r.StartAutomatic();
        CHECK(synth_mode);
      } else {
        r.Settle();
      }
      if (!engine) {
        CHECK(codec.callback_ == &Process);
      }
      hashes[placement] = MixOptionsHash(&r);
    }
    if (engine) {
      CHECK(hashes[1] == hashes[0]);
      CHECK(hashes[2] == hashes[0]);
      CHECK(hashes[3] == hashes[0]);
      CHECK(hashes[4] == hashes[0]);
    }
  }
  // Through the audio callback: the input rings it before the buffer, and
  // a Snap and trigger hit strikes it after the silent grains, also in the
  // feedback.
  for (int placement = 1; placement < 4; ++placement) {
    Rig r(false, false);
    settings.set_synth(SYNTH_BEADS);
    settings.set_attack_mode(ATTACK_MODE_SNAP_AND_TRIGGER);
    settings.SaveState();
    const uint8_t entry[] = { FEATURE_RESONATOR, uint8_t(placement) };
    BootWithProfile(&r, entry, 1);
    PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 32768;
    // Quiet input, as for Hit(); before the buffer it would ring on it.
    r.audio = placement != RESONATOR_BEFORE_BUFFER ? 0x1000000 : 0;
    r.Settle();
    r.Tick(300, true);
    CHECK(ResonatorEnergy() == 0.0f);
    int first;
    bool led;
    Hit(&r, &first, &led);
    CHECK(first == 1 && led);
    CHECK(ResonatorEnergy() > 0.0f);
  }
  settings.set_attack_mode(ATTACK_MODE_OFF);
  settings.SaveState();
  // The factory profile omits it.
  Rig r(false, false);
  r.Reboot(false);
  CHECK(processor.options_ == 0);
}

// Tap [A]: a short press, released at once.
void TapAssign(Rig* r) {
  test_down[SWITCH_ASSIGN] = true;
  r->Tick(30, true);
  test_down[SWITCH_ASSIGN] = false;
  r->Tick(30, true);
}

bool ControlsEqual(const ResonatorControls& c, float structure,
    float brightness, float damping, float position, float amount) {
  return c.structure == structure && c.brightness == brightness &&
      c.damping == damping && c.position == position && c.amount == amount;
}

// Page 5 moves the resonator live and saves; Hygrostat's exact values win.
void TestResonatorPage() {
  test_checker.Start("TestResonatorPage");
  Rig r(false, false);
  r.Settle();
  const Profile& profile = settings.profile();
  CHECK(profile.Page(13) == FEATURE_RESONATOR);
  CHECK(profile.Page(14) == FEATURE_RESONATOR_MATERIAL);
  CHECK(profile.Page(15) == FEATURE_RESONATOR_RING);
  CHECK(settings.FeatureValue(FEATURE_RESONATOR) == RESONATOR_OFF);
  CHECK(settings.FeatureValue(FEATURE_RESONATOR_MATERIAL) == 1);
  CHECK(settings.FeatureValue(FEATURE_RESONATOR_RING) == 1);
  CHECK(processor.options_ == 0);
  CHECK(!processor.resonator_controls_set_);
  const uint16_t flags[] = {
    0,
    Processor::OPTION_FLAG_RESONATOR_GRAINS,
    Processor::OPTION_FLAG_RESONATOR_INPUT,
    Processor::OPTION_FLAG_RESONATOR_GRAINS |
        Processor::OPTION_FLAG_RESONATOR_INPUT,
    Processor::OPTION_FLAG_RESONATOR_GRAINS |
        Processor::OPTION_FLAG_RESONATOR_CHORD
  };
  const int restarts = codec.restarts_;
  for (int placement = 1; placement < 8; ++placement) {
    settings.SetFeatureValue(FEATURE_RESONATOR, placement % 5);
    r.Tick(2, true);
    CHECK(processor.options_ == flags[placement % 5]);
    CHECK(codec.callback_ == &Process);
  }
  CHECK(codec.restarts_ == restarts);
  settings.SetFeatureValue(FEATURE_RESONATOR, RESONATOR_AFTER_GRAINS);
  for (int material = 0; material < kNumResonatorMaterials; ++material) {
    for (int ring = 0; ring < 4; ++ring) {
      settings.SetFeatureValue(FEATURE_RESONATOR_MATERIAL, material);
      settings.SetFeatureValue(FEATURE_RESONATOR_RING, ring);
      r.Tick(2, true);
      CHECK(ControlsEqual(processor.resonator_controls_,
          kResonatorMaterials[material].structure,
          kResonatorMaterials[material].brightness,
          kResonatorRingTimes[ring], kResonatorPosition, 1.0f));
      CHECK(processor.resonator_controls_.modes ==
          kResonatorMaterials[material].modes);
    }
  }
  // Off, the controls are left alone.
  settings.SetFeatureValue(FEATURE_RESONATOR, RESONATOR_OFF);
  settings.SetFeatureValue(FEATURE_RESONATOR_MATERIAL, 1);
  r.Tick(2, true);
  CHECK(processor.options_ == 0);
  CHECK(processor.resonator_controls_.modes ==
      kResonatorMaterials[kNumResonatorMaterials - 1].modes);
  // Saved: a power cycle brings it back, before the buffer from the start.
  settings.SetFeatureValue(FEATURE_RESONATOR, RESONATOR_BEFORE_BUFFER);
  settings.SetFeatureValue(FEATURE_RESONATOR_MATERIAL, 3);
  settings.SetFeatureValue(FEATURE_RESONATOR_RING, 0);
  settings.SaveOptions();
  r.Reboot(false);
  CHECK(settings.FeatureValue(FEATURE_RESONATOR) == RESONATOR_BEFORE_BUFFER);
  CHECK(settings.FeatureValue(FEATURE_RESONATOR_MATERIAL) == 3);
  CHECK(settings.FeatureValue(FEATURE_RESONATOR_RING) == 0);
  CHECK(processor.options_ == Processor::OPTION_FLAG_RESONATOR_INPUT);
  r.Settle();
  CHECK(ControlsEqual(processor.resonator_controls_,
      kResonatorMaterials[3].structure, kResonatorMaterials[3].brightness,
      kResonatorRingTimes[0], kResonatorPosition, 1.0f));
  settings.SetFeatureValue(FEATURE_RESONATOR, RESONATOR_OFF);
  settings.SetFeatureValue(FEATURE_RESONATOR_MATERIAL, 1);
  settings.SetFeatureValue(FEATURE_RESONATOR_RING, 1);
  settings.SaveOptions();
  // Exact values replace the curated ones; the others stay curated.
  const uint8_t exact[] = {
    FEATURE_RESONATOR, RESONATOR_AFTER_GRAINS,
    FEATURE_RESONATOR_STRUCTURE, 64,
    FEATURE_RESONATOR_DAMPING, 10,
    FEATURE_RESONATOR_POSITION, 255,
    FEATURE_RESONATOR_AMOUNT, 32
  };
  BootWithProfile(&r, exact, 5);
  CHECK(settings.profile().Page(13) == FEATURE_NONE);
  r.Settle();
  CHECK(processor.options_ == Processor::OPTION_FLAG_RESONATOR_GRAINS);
  CHECK(ControlsEqual(processor.resonator_controls_, 0.25f,
      kResonatorMaterials[1].brightness, 10.0f / 256.0f, 255.0f / 256.0f,
      0.25f));
  settings.SetFeatureValue(FEATURE_RESONATOR_MATERIAL, 3);
  settings.SetFeatureValue(FEATURE_RESONATOR_RING, 3);
  r.Tick(2, true);
  CHECK(ControlsEqual(processor.resonator_controls_, 0.25f,
      kResonatorMaterials[3].brightness, 10.0f / 256.0f, 255.0f / 256.0f,
      0.25f));
  // An exact structure is Rings' curve under Drizzlet's objects too.
  settings.SetFeatureValue(FEATURE_RESONATOR_MATERIAL, 5);
  r.Tick(2, true);
  CHECK(processor.resonator_controls_.structure == 0.25f);
  CHECK(processor.resonator_controls_.brightness ==
      kResonatorMaterials[5].brightness);
  CHECK(processor.resonator_controls_.modes == NULL);
  const uint8_t bright[] = {
    FEATURE_RESONATOR, RESONATOR_BEFORE_BUFFER,
    FEATURE_RESONATOR_BRIGHTNESS, 0
  };
  BootWithProfile(&r, bright, 2);
  r.Settle();
  CHECK(ControlsEqual(processor.resonator_controls_,
      kResonatorMaterials[1].structure, 0.0f, kResonatorRingTimes[1],
      kResonatorPosition, 1.0f));
  // An exact brightness keeps the object's modes.
  settings.SetFeatureValue(FEATURE_RESONATOR_MATERIAL, 5);
  r.Tick(2, true);
  CHECK(processor.resonator_controls_.brightness == 0.0f);
  CHECK(processor.resonator_controls_.modes == kResonatorMaterials[5].modes);
}

// [A] taps reach resonator damping after the other destinations, while the
// resonator is on; the CV then moves damping and no mix knob.
void TestSpectralResonatorAssignment() {
  test_checker.Start("TestSpectralResonatorAssignment");
  Rig r(false, false);
  r.cv_patched[CV_ADC_CHANNEL_ASSIGN] = true;
  r.Settle();
  settings.SetFeatureValue(FEATURE_RESONATOR, RESONATOR_AFTER_GRAINS);
  r.Tick(10, true);
  for (int i = 0; i < 3; ++i) {
    TapAssign(&r);
  }
  CHECK(ui.resonator_assigned());
  ui.set_freeze_button_state(true);
  settings.set_spectral(true);
  r.Tick(20, true);
  CHECK(!processor.spectral());
  CHECK(ui.resonator_assigned());
  ui.set_freeze_button_state(false);
  r.Settle();
  CHECK(processor.spectral());
  CHECK(!ui.resonator_assigned());
  settings.mutable_state()->assignable_cv_destination = 2;
  TapAssign(&r);
  CHECK(!ui.resonator_assigned());
  CHECK(settings.state().assignable_cv_destination == 0);

  // A control snapshot from the last granular block may still hold feedback.
  processor.resonator_controls_.hold_feedback = true;
  processor.resonator_controls_.feedback = 0.0f;
  r.cv[CV_ADC_CHANNEL_ASSIGN] = 10000;
  r.Tick(10, false);
  CHECK(processor.spectral_processor_.feedback_ > 0.0f);
}

void TestEffectResonatorAssignment() {
  test_checker.Start("TestEffectResonatorAssignment");
  extern uint8_t active_processor_mode;
  const ProcessorMode modes[3] = {
    PROCESSOR_OLIVERB, PROCESSOR_ABYSS, PROCESSOR_RESONESTOR
  };
  for (int i = 0; i < 3; ++i) {
    Rig r(false, false);
    r.cv_patched[CV_ADC_CHANNEL_ASSIGN] = true;
    r.Settle();
    settings.SetFeatureValue(FEATURE_RESONATOR, RESONATOR_AFTER_GRAINS);
    r.Tick(10, true);
    for (int tap = 0; tap < 3; ++tap) {
      TapAssign(&r);
    }
    CHECK(ui.resonator_assigned());
    // The reverbs replace the granular engine: the CV returns to FEEDBACK.
    settings.SetFeatureValue(FEATURE_PROCESSOR, modes[i]);
    r.Settle();
    CHECK(active_processor_mode == modes[i]);
    CHECK(!ui.resonator_assigned());
    settings.mutable_state()->assignable_cv_destination = 2;
    TapAssign(&r);
    CHECK(!ui.resonator_assigned());
    CHECK(settings.state().assignable_cv_destination == 0);
    settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_GRANULAR);
    r.Settle();
    CHECK(active_processor_mode == PROCESSOR_GRANULAR);
    settings.mutable_state()->assignable_cv_destination = 2;
    TapAssign(&r);
    CHECK(ui.resonator_assigned());
  }
}

void TestResonatorDampingCv() {
  test_checker.Start("TestResonatorDampingCv");
  Rig r(false, false);
  r.cv_patched[CV_ADC_CHANNEL_ASSIGN] = true;
  r.Settle();
  // Off, the cycle is stock.
  for (int tap = 0; tap < 4; ++tap) {
    TapAssign(&r);
    CHECK(settings.state().assignable_cv_destination == (tap + 1) % 3);
    CHECK(!ui.resonator_assigned());
  }
  settings.SetFeatureValue(FEATURE_RESONATOR, RESONATOR_AFTER_GRAINS);
  r.Tick(2, true);
  TapAssign(&r);
  CHECK(settings.state().assignable_cv_destination == 2);
  TapAssign(&r);
  CHECK(ui.resonator_assigned());
  CHECK(settings.state().assignable_cv_destination == 0);
  CHECK(!settings.width_assigned() && !settings.diffusion_assigned());
  // The CV adds to Ring time's damping; FEEDBACK does not move.
  float feedback[2];
  for (int step = 0; step < 2; ++step) {
    r.cv[CV_ADC_CHANNEL_ASSIGN] = step ? 20000 : 32768;
    r.Tick(200, true);
    const float cv = cv_reader.cv(CV_ADC_CHANNEL_ASSIGN) - 0.002f;
    float damping = kResonatorRingTimes[1] + cv;
    CONSTRAIN(damping, 0.0f, 0.9995f);
    CHECK(processor.resonator_controls_.damping == damping);
    CHECK(!step || fabsf(damping - kResonatorRingTimes[1]) > 0.05f);
    feedback[step] = processor.processor_digital_.feedback_;
  }
  CHECK(feedback[0] == feedback[1]);
  // Held below the end of Rings' damping table.
  r.cv[CV_ADC_CHANNEL_ASSIGN] = 0;
  r.Tick(200, true);
  CHECK(processor.resonator_controls_.damping == 0.9995f);
  // The LEDs show page 5's: FEEDBACK and REVERB pulse, DRY/WET is dark.
  bool lit = false;
  for (int ms = 0; ms < 1100; ++ms) {
    r.Tick(1, false);
    const uint8_t* led = &ui.leds_.intensity_[LED_ASSIGN_1];
    CHECK(led[Ui::MIX_PARAMETER_DRY_WET] == 0);
    CHECK(led[Ui::MIX_PARAMETER_FEEDBACK] == led[Ui::MIX_PARAMETER_REVERB]);
    lit = lit || led[Ui::MIX_PARAMETER_FEEDBACK] > 128;
  }
  CHECK(lit);
  // Next tap: FEEDBACK again, and the CV moves it.
  TapAssign(&r);
  CHECK(!ui.resonator_assigned());
  CHECK(settings.state().assignable_cv_destination == 0);
  r.Tick(200, true);
  CHECK(processor.processor_digital_.feedback_ != feedback[0]);
  // The synths, where it does not run, return the CV to FEEDBACK.
  TapAssign(&r);
  TapAssign(&r);
  TapAssign(&r);
  CHECK(ui.resonator_assigned());
  ui.set_synth_mode(true);
  SysTick_Handler();
  CHECK(!ui.resonator_assigned());
  ui.set_synth_mode(false);
  // Turning the resonator off returns the CV to FEEDBACK.
  TapAssign(&r);
  TapAssign(&r);
  TapAssign(&r);
  CHECK(ui.resonator_assigned());
  settings.SetFeatureValue(FEATURE_RESONATOR, RESONATOR_OFF);
  r.Tick(2, true);
  CHECK(!ui.resonator_assigned());
  CHECK(settings.state().assignable_cv_destination == 0);
  // Not saved: a power cycle starts at FEEDBACK.
  settings.SetFeatureValue(FEATURE_RESONATOR, RESONATOR_AFTER_GRAINS);
  r.Tick(2, true);
  TapAssign(&r);
  TapAssign(&r);
  TapAssign(&r);
  CHECK(ui.resonator_assigned());
  r.Reboot(false);
  CHECK(!ui.resonator_assigned());
  CHECK(settings.state().assignable_cv_destination == 0);
}

// Through the audio callback, Attacks Off: a SEED press strikes it; the
// press that unlatches SEED at power-up does not.
void TestResonatorSeedCallback() {
  test_checker.Start("TestResonatorSeedCallback");
  Rig r(false, false);
  settings.set_attack_mode(ATTACK_MODE_OFF);
  settings.SaveState();
  const uint8_t entry[] = { FEATURE_RESONATOR, RESONATOR_AFTER_GRAINS };
  BootWithProfile(&r, entry, 1);
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 32768;
  r.audio = 0;
  r.Settle();
  CHECK(ui.seed_button_locked());
  CHECK(ResonatorEnergy() == 0.0f);
  for (int press = 0; press < 2; ++press) {
    test_down[SWITCH_SEED] = true;
    r.Tick(20, true);
    test_down[SWITCH_SEED] = false;
    r.Tick(20, true);
    CHECK((ResonatorEnergy() > 0.0f) == bool(press));
  }
  // Patched and latched, each edge at the jack strikes it.
  r.seed_patched = true;
  BootWithProfile(&r, entry, 1);
  r.Settle();
  CHECK(processor.options_ == Processor::OPTION_FLAG_RESONATOR_GRAINS);
  CHECK(ui.seed_button_locked());
  CHECK(ResonatorEnergy() == 0.0f);
  test_seed_input = true;
  r.Tick(20, true);
  CHECK(ResonatorEnergy() > 0.0f);
  test_seed_input = false;
}

// The factory profile with one feature's action slot moved, as a Hygrostat
// layout can place it.
void MoveAction(uint8_t* block, uint8_t feature, uint8_t action) {
  for (int i = 0; i < block[5]; ++i) {
    uint8_t* entry = block + 16 + 6 * i;
    if (entry[0] == feature) {
      entry[5] = action;
    }
  }
  const size_t bytes = 6 * block[5];
  const uint32_t crc = Profile::Crc32(block, 16 + bytes);
  for (size_t i = 0; i < 4; ++i) {
    block[16 + bytes + i] = crc >> (8 * i);
  }
}

void PressMediaChord(Rig* r, Switch button) {
  test_down[SWITCH_MEDIA] = true;
  r->Tick(20, true);
  test_down[button] = true;
  r->Tick(20, true);
  test_down[button] = false;
  test_down[SWITCH_MEDIA] = false;
  r->Tick(20, true);
}

void TestUnsupportedTrimPreservesFreeze() {
  test_checker.Start("TestUnsupportedTrimPreservesFreeze");
  const ProcessorMode modes[] = {
    PROCESSOR_SPECTRAL, PROCESSOR_OLIVERB, PROCESSOR_ABYSS,
    PROCESSOR_RESONESTOR
  };
  for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i) {
    Rig r(false, false);
    settings.SetFeatureValue(FEATURE_PROCESSOR, modes[i]);
    settings.SaveOptions();
    r.Reboot(false);
    r.Settle();
    CHECK(ui.active_processor_ == modes[i]);
    test_down[SWITCH_FREEZE] = true;
    r.Tick(20, true);
    test_down[SWITCH_FREEZE] = false;
    r.Tick(20, true);
    CHECK(ui.freeze_button_state() && ui.freeze_led_state());
    settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_GRANULAR);
    r.Tick(20, true);
    CHECK(ui.processor_mode() == PROCESSOR_GRANULAR);
    CHECK(ui.active_processor_ == modes[i]);
    const uint32_t writes = test_writes;
    PressMediaChord(&r, SWITCH_FREEZE);
    CHECK(ui.freeze_button_state() && ui.freeze_led_state());
    CHECK(!ui.trim_flag());
    CHECK(ui.active_processor_ == modes[i]);
    CHECK(ui.gestures_.cue().pulses == PULSE_DOUBLE);
    CHECK(ui.gestures_.cue().color.r == 255);
    CHECK(!ui.gestures_.cue().color.g && !ui.gestures_.cue().color.b);
    CHECK(test_writes == writes);
  }
}

// One callback with the given events, as the patched SEED and FREEZE jacks.
void EventBlock(const Codec::Event* events) {
  Codec::Frame in[kMaxCodecBlockSize] = { };
  Codec::Frame out[kMaxCodecBlockSize];
  in_audio = true;
  codec.callback_(events, in, out, codec.block_size_);
  in_audio = false;
}

// Short SEED and FREEZE pulses reach the Resonestor's voices, SEED 2.5 ms late.
void TestResonestorEdges() {
  test_checker.Start("TestResonestorEdges");
  extern Resonestor resonestor;
  Rig r(false, false);
  r.seed_patched = true;
  settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_RESONESTOR);
  r.Settle();
  for (int pulses = 1; pulses <= 2; ++pulses) {
    const int voice = resonestor.voice();
    Codec::Event events[kMaxCodecBlockSize] = { };
    for (int i = 0; i < pulses; ++i) {
      events[2 * i] = Codec::EVENT_SEED;
    }
    EventBlock(events);
    CHECK(resonestor.voice() == voice);
    r.Tick(10, true);
    CHECK(resonestor.voice() == (pulses & 1 ? !voice : voice));
  }
  const int voice = resonestor.voice();
  Codec::Event events[kMaxCodecBlockSize] = { };
  events[2] = Codec::EVENT_FREEZE;
  EventBlock(events);
  CHECK(resonestor.voice() == !voice);
}

// Under FREEZE the sounding voice is the one every pluck lands on: its fade
// shows the notice, sample by sample, and jumps back at the pluck.
Resonestor::Trace resonestor_trace[64 * kMaxCodecBlockSize];

// Blocks with FREEZE held and a jack edge at sample `edge` from the start.
void RecordNotice(int blocks, int edge) {
  extern Resonestor resonestor;
  resonestor.set_trace(resonestor_trace);
  for (int block = 0; block < blocks; ++block) {
    Codec::Event events[kMaxCodecBlockSize];
    for (size_t i = 0; i < codec.block_size_; ++i) {
      const int n = block * codec.block_size_ + i;
      events[i] = Codec::Event(Codec::EVENT_FREEZE |
          (edge >= 0 && n >= edge && n < edge + 4 ? Codec::EVENT_SEED : 0));
    }
    EventBlock(events);
  }
  resonestor.set_trace(NULL);
}

// Samples where the fade comes back up: the plucks.
std::vector<int> Plucks(int voice, int samples) {
  std::vector<int> plucks;
  for (int i = 1; i < samples; ++i) {
    // A jump back: a pulse still waiting takes a first step at once.
    if (resonestor_trace[i].fade[voice] -
        resonestor_trace[i - 1].fade[voice] > 0.1f) {
      plucks.push_back(i);
    }
  }
  return plucks;
}

void TestResonestorNotice() {
  test_checker.Start("TestResonestorNotice");
  extern Resonestor resonestor;
  extern uint8_t active_processor_mode;
  for (int media = 0; media < 3; ++media) {
    // The jack, its edge off the start of a block.
    {
      Rig r(false, false);
      r.seed_patched = true;
      settings.mutable_state()->media = media;
      settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_RESONESTOR);
      r.Settle();
      // FREEZE after the engine change, which waits for it to be off.
      test_freeze_input = true;
      r.Tick(20, true);
      CHECK(active_processor_mode == PROCESSOR_RESONESTOR);
      const int size = codec.block_size_;
      const int delay = 10 * size;
      const int voice = resonestor.voice();
      const int edge = 3;
      RecordNotice(14, edge);
      const std::vector<int> plucks = Plucks(voice, 14 * size);
      CHECK(plucks.size() == 1 && plucks[0] == edge + delay - 1);
      // Its notice is used up: the voice starts at full level.
      CHECK(resonestor_trace[edge + delay - 1].fade[voice] == 1.0f);
      CHECK(resonestor_trace[edge - 1].fade[voice] == 1.0f);
      CHECK(resonestor_trace[edge].fade[voice] < 1.0f);
      CHECK(resonestor_trace[edge + delay - 2].fade[voice] < 0.01f);
      CHECK(resonestor.voice() == voice);
      test_freeze_input = false;
    }
    // The button, with nothing in the SEED jack.
    {
      Rig r(false, false);
      settings.mutable_state()->media = media;
      settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_RESONESTOR);
      r.Settle();
      // FREEZE after the engine change, which waits for it to be off.
      test_freeze_input = true;
      r.Tick(20, true);
      CHECK(active_processor_mode == PROCESSOR_RESONESTOR);
      const int size = codec.block_size_;
      const int delay = 10 * size;
      const int voice = resonestor.voice();
      test_down[SWITCH_SEED] = true;
      // The button is read by the interface, not by the audio callback.
      for (int i = 0; i < 20 && !ui.seed_button_state(); ++i) {
        SysTick_Handler();
        RunMainLoop();
      }
      CHECK(ui.seed_button_state());
      RecordNotice(14, -1);
      const std::vector<int> plucks = Plucks(voice, 14 * size);
      CHECK(plucks.size() == 1 && plucks[0] == delay);
      CHECK(resonestor_trace[0].fade[voice] < 1.0f);
      CHECK(resonestor_trace[delay - 1].fade[voice] < 0.01f);
      test_down[SWITCH_SEED] = false;
      test_freeze_input = false;
    }
    // Both, the jack's pulse starting while the button's waits.
    {
      Rig r(false, false);
      r.seed_patched = true;
      settings.mutable_state()->media = media;
      settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_RESONESTOR);
      r.Settle();
      // FREEZE after the engine change, which waits for it to be off.
      test_freeze_input = true;
      r.Tick(20, true);
      CHECK(active_processor_mode == PROCESSOR_RESONESTOR);
      const int size = codec.block_size_;
      const int delay = 10 * size;
      const int voice = resonestor.voice();
      test_down[SWITCH_SEED] = true;
      // The button is read by the interface, not by the audio callback.
      for (int i = 0; i < 20 && !ui.seed_button_state(); ++i) {
        SysTick_Handler();
        RunMainLoop();
      }
      CHECK(ui.seed_button_state());
      const int edge = 3 * size + 5;
      RecordNotice(18, edge);
      const std::vector<int> plucks = Plucks(voice, 18 * size);
      CHECK(plucks.size() == 2 && plucks[0] == delay &&
          plucks[1] == edge + delay - 1);
      // Nothing is left waiting.
      CHECK(resonestor_trace[18 * size - 1].fade[voice] == 1.0f);
      test_down[SWITCH_SEED] = false;
      test_freeze_input = false;
    }
  }
}

// Each attenurandomizer reaches the Resonestor and draws at a pluck; at noon
// nothing moves.
void TestResonestorRandom() {
  test_checker.Start("TestResonestorRandom");
  extern Resonestor resonestor;
  const PotsAdcChannel amount[] = { POTS_ADC_CHANNEL_PITCH_AMOUNT,
      POTS_ADC_CHANNEL_SIZE_AMOUNT, POTS_ADC_CHANNEL_SHAPE_AMOUNT,
      POTS_ADC_CHANNEL_TIME_AMOUNT };
  for (int which = -1; which < Resonestor::RANDOM_LAST; ++which) {
    Rig r(false, false);
    r.seed_patched = true;
    for (int i = 0; i < Resonestor::RANDOM_LAST; ++i) {
      PotsAdc::values_[amount[i]] = i == which ? 0 : 32768;
    }
    PotsAdc::values_[POTS_ADC_CHANNEL_SIZE] = 32768;
    settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_RESONESTOR);
    r.Settle();
    std::vector<float> tap, ratio, comb;
    for (int pluck = 0; pluck < 12; ++pluck) {
      Codec::Event events[kMaxCodecBlockSize] = { };
      events[0] = Codec::EVENT_SEED;
      EventBlock(events);
      r.Tick(12, true);
      tap.push_back(resonestor.tap(0));
      ratio.push_back(resonestor.tap(3) / resonestor.tap(0));
      comb.push_back(resonestor.burst_comb());
    }
    const std::vector<float>& measured = which == Resonestor::RANDOM_CHORD
        ? ratio : (which == Resonestor::RANDOM_BURST ? comb : tap);
    int moved = 0;
    for (size_t i = 1; i < measured.size(); ++i) {
      moved += fabsf(measured[i] - measured[i - 1]) > 1e-3f * measured[i];
    }
    if (which < 0) {
      for (size_t i = 1; i < tap.size(); ++i) {
        CHECK(fabsf(tap[i] - tap[0]) < 1e-3f * tap[0]);
        CHECK(comb[i] == comb[0]);
      }
    } else {
      CHECK(moved >= 3);
    }
  }
}

// The SEED LED follows the jack's gate in its own block, in both engines.
void TestDedicatedSeedLed() {
  test_checker.Start("TestDedicatedSeedLed");
  const ProcessorMode modes[] = { PROCESSOR_ABYSS, PROCESSOR_RESONESTOR };
  for (int m = 0; m < 2; ++m) {
    Rig r(false, false);
    r.seed_patched = true;
    settings.SetFeatureValue(FEATURE_PROCESSOR, modes[m]);
    r.Settle();
    CHECK(!ui.seed_led_state_);
    test_seed_input = true;
    r.Block();
    CHECK(ui.seed_led_state_);
    test_seed_input = false;
    r.Block();
    CHECK(!ui.seed_led_state_);
  }
}

// A held SEED button masks no pulse on the jack, and a high jack no press.
void TestResonestorButtonAndJack() {
  test_checker.Start("TestResonestorButtonAndJack");
  extern Resonestor resonestor;
  Rig r(false, false);
  r.seed_patched = true;
  settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_RESONESTOR);
  r.Settle();
  test_down[SWITCH_SEED] = true;
  r.Tick(20, true);
  int voice = resonestor.voice();
  Codec::Event events[kMaxCodecBlockSize] = { };
  events[0] = Codec::EVENT_SEED;
  EventBlock(events);
  r.Tick(10, true);
  CHECK(resonestor.voice() == !voice);
  test_down[SWITCH_SEED] = false;
  r.Tick(20, true);
  test_seed_input = true;
  r.Tick(20, true);
  voice = resonestor.voice();
  test_down[SWITCH_SEED] = true;
  r.Tick(20, true);
  CHECK(resonestor.voice() == !voice);
  test_down[SWITCH_SEED] = false;
  test_seed_input = false;
}

// PITCH moving with a SEED pulse reaches the new voice only: the ringing one
// keeps its tune while the pulse is delayed.
void TestResonestorHeldPitch() {
  test_checker.Start("TestResonestorHeldPitch");
  extern Resonestor resonestor;
  Rig r(false, false);
  r.seed_patched = true;
  PotsAdc::values_[POTS_ADC_CHANNEL_PITCH] = 32768;
  settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_RESONESTOR);
  r.Settle();
  const int voice = resonestor.voice();
  const float tap = resonestor.tap(0);
  PotsAdc::values_[POTS_ADC_CHANNEL_PITCH] = 65535;
  Codec::Event events[kMaxCodecBlockSize] = { };
  events[0] = Codec::EVENT_SEED;
  EventBlock(events);
  CHECK(resonestor.tap(0) == tap);
  for (int block = 1; block < 9; ++block) {
    r.Block();
    CHECK(resonestor.voice() == voice);
    CHECK(resonestor.tap(0) == tap);
  }
  r.Block();
  CHECK(resonestor.voice() == !voice);
  CHECK(resonestor.tap(0) < 0.9f * tap);
  // Heard, the pitch follows the knob again.
  const float heard = resonestor.tap(0);
  PotsAdc::values_[POTS_ADC_CHANNEL_PITCH] = 32768;
  r.Tick(20, true);
  CHECK(resonestor.tap(0) > heard);
}

// A pulse still in the delay when the SEED cable comes out never plays.
void TestResonestorReplug() {
  test_checker.Start("TestResonestorReplug");
  extern Resonestor resonestor;
  Rig r(false, false);
  r.seed_patched = true;
  settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_RESONESTOR);
  r.Settle();
  // Control the detector's decision independently of the audio callback.
  normalization_detector.Stop();
  bool& normalized = normalization_detector.normalized_[
      NORMALIZATION_DETECTOR_CHANNEL_SEED];
  normalized = false;
  const int voice = resonestor.voice();
  test_seed_input = true;
  r.Block();
  CHECK(resonestor.voice() == voice);

  r.seed_patched = false;
  test_seed_input = false;
  normalization_detector.prescaler_count_ = 1;
  normalization_detector.decision_count_ =
      NormalizationDetector::kProbeSequenceDuration - 1;
  normalization_detector.mismatch_count_[NORMALIZATION_DETECTOR_CHANNEL_SEED]
      = 0;
  r.Block();
  CHECK(normalized);
  normalization_detector.Stop();
  r.seed_patched = true;
  normalized = false;
  r.Tick(20, true);
  CHECK(resonestor.voice() == voice);
}

// The Resonestor through the firmware: SEED plucks it with silent inputs at
// every quality, and it hands over to Abyss, back, and to Granular.
void TestResonestorCallback() {
  test_checker.Start("TestResonestorCallback");
  extern uint8_t active_processor_mode;
  for (int media = 0; media < 4; ++media) {
    Rig r(false, false);
    PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 65535;
    settings.mutable_state()->media = media;
    r.Settle();
    const ProcessorMode modes[] = {
      PROCESSOR_RESONESTOR, PROCESSOR_ABYSS, PROCESSOR_RESONESTOR,
      PROCESSOR_GRANULAR, PROCESSOR_RESONESTOR
    };
    for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i) {
      settings.SetFeatureValue(FEATURE_PROCESSOR, modes[i]);
      r.Settle();
      CHECK(active_processor_mode == modes[i]);
      if (modes[i] != PROCESSOR_RESONESTOR) {
        continue;
      }
      std::vector<int32_t> quiet;
      r.peaks = &quiet;
      r.Tick(50, true);
      std::vector<int32_t> plucked;
      r.peaks = &plucked;
      test_down[SWITCH_SEED] = true;
      r.Tick(50, true);
      test_down[SWITCH_SEED] = false;
      r.Tick(50, true);
      r.peaks = NULL;
      CHECK(*std::max_element(quiet.begin(), quiet.end()) < (1 << 24));
      CHECK(*std::max_element(plucked.begin(), plucked.end()) > (1 << 24));
    }
  }
}

// Feature 53 is retired (#309): its profiles load and its chord does nothing.
void TestManualDelayRetired() {
  test_checker.Start("TestManualDelayRetired");
  Rig r(false, false);
  r.audio = 0x10000000;
  for (int i = 0; i < 4; ++i) {
    const bool freeze = i & 1;
    // With Delay mode Disabled the chord was the only way into delay.
    const uint8_t mode = i < 2 ? DELAY_MODE_WIDE_DETENT : DELAY_MODE_NEVER;
    const bool delays = mode != DELAY_MODE_NEVER;
    uint8_t block[kProfileSize];
    const uint8_t entries[] = {
      FEATURE_MANUAL_DELAY, 1, FEATURE_DELAY, mode, FEATURE_MIX_LAW, 1
    };
    BuildProfile(block, entries, 3);
    const Switch button = freeze ? SWITCH_FREEZE : SWITCH_SEED;
    MoveAction(block, freeze ? FEATURE_TRIM : FEATURE_MONOPHONIC, 0);
    MoveAction(block, FEATURE_MANUAL_DELAY,
        freeze ? ACTION_FREEZE : ACTION_SEED);
    FlashProfile(block);
    PotsAdc::values_[POTS_ADC_CHANNEL_SIZE] = 32768;
    r.Reboot(false);
    r.Tick(2300, true);
    // The rest of the profile loads.
    CHECK(!settings.profile_locked());
    CHECK(ui.delay_mode() == mode);
    CHECK(settings.profile().entry(FEATURE_MIX_LAW).value == 1);

    const State before = settings.state();
    ui.gestures_.cue_active_ = false;
    PressMediaChord(&r, button);
    r.Tick(2300, true);
    CHECK(!processor.delay_active());
    CHECK(!ui.gestures_.cue_active_);
    CHECK(!ui.freeze_button_state() && !ui.trim_flag());
    CHECK(!memcmp(&before, &settings.state(), sizeof(State)));

    // SIZE switches as with the feature Off, and the chord leaves it.
    PotsAdc::values_[POTS_ADC_CHANNEL_SIZE] = 65535;
    r.Tick(2300, true);
    CHECK(processor.delay_active() == delays);
    PressMediaChord(&r, button);
    r.Tick(2300, true);
    CHECK(processor.delay_active() == delays);
    CHECK(processor.processor_digital_.filter_mode_.wide_detent == delays);
  }
  FlashProfile(factory_profile);
}

// Reject profiles whose [A] hold prevents returning to automatic gain
// (#291); the standard controls' hold restores it.
void TestHoldActionRestartsAutoGain() {
  test_checker.Start("TestHoldActionRestartsAutoGain");
  const uint8_t features[] = { FEATURE_MONOPHONIC, FEATURE_TRIM };
  const uint8_t synth_start[] = { ACTION_SEED, ACTION_FREEZE };
  for (int i = 0; i < 2; ++i) {
    Rig r(false, false);
    uint8_t block[kProfileSize];
    BuildProfile(block, NULL, 0);
    MoveAction(block, FEATURE_SYNTH_START, synth_start[i]);
    MoveAction(block, features[i], ACTION_HOLD);
    FlashProfile(block);
    r.Reboot(false);
    CHECK(settings.profile_locked());
    CHECK(settings.profile().Action(ACTION_HOLD) == FEATURE_SYNTH_START);
    settings.mutable_state()->gain = 200;
    r.audio = 0x10000000;
    r.Settle();
    r.HoldMedia(true);
    CHECK(settings.state().gain == 0);
    FlashProfile(factory_profile);
  }
  // Monophonic and Buffer trim may still swap their own gestures.
  Rig r(false, false);
  uint8_t block[kProfileSize];
  BuildProfile(block, NULL, 0);
  MoveAction(block, FEATURE_MONOPHONIC, ACTION_FREEZE);
  MoveAction(block, FEATURE_TRIM, ACTION_SEED);
  FlashProfile(block);
  r.Reboot(false);
  CHECK(!settings.profile_locked());
  CHECK(settings.profile().Action(ACTION_SEED) == FEATURE_TRIM);
  FlashProfile(factory_profile);
}

// Synth start on an options page with no gesture is refused (#292): Manual
// would leave nothing to start the synth. The standard controls' hold does.
void TestManualSynthStartNeedsGesture() {
  test_checker.Start("TestManualSynthStartNeedsGesture");
  Rig r(true, true);
  uint8_t block[kProfileSize];
  BuildProfile(block, NULL, 0);
  MoveAction(block, FEATURE_SYNTH_START, ACTION_NONE);
  FlashProfile(block);
  r.Reboot(false);
  CHECK(settings.profile_locked());
  CHECK(settings.self_play_on_request());
  CHECK(settings.profile().Action(ACTION_HOLD) == FEATURE_SYNTH_START);
  r.Settle();
  r.Advance(11000);
  RunMainLoop();
  CHECK(!synth_mode);
  r.HoldMedia(true);
  r.Settle();
  CHECK(synth_mode);
  FlashProfile(factory_profile);
}

// A slow [A] gesture is not pre-empted by the hold (#289): the hold acts on
// release, and only when nothing else was done while [A] was down.
void TestSlowMediaGestures() {
  test_checker.Start("TestSlowMediaGestures");
  Rig r(false, false);
  r.Settle();
  settings.mutable_state()->gain = 200;
  settings.SaveState();
  // Width, then diffusion, two seconds into the hold: the gain stays.
  const PotsAdcChannel knobs[] = {
    POTS_ADC_CHANNEL_DRY_WET, POTS_ADC_CHANNEL_REVERB
  };
  for (int k = 0; k < 2; ++k) {
    test_down[SWITCH_MEDIA] = true;
    r.Tick(2000, true);
    CHECK(settings.state().gain == 200);
    PotsAdc::values_[knobs[k]] = 40000;
    r.Tick(100, true);
    test_down[SWITCH_MEDIA] = false;
    r.Tick(50, true);
    CHECK(settings.state().gain == 200);
    PotsAdc::values_[knobs[k]] = 0;
    r.Tick(50, true);
  }
  CHECK(settings.stereo_width() != 0 && settings.diffusion_set());
  // FREEZE two seconds in trims, clearing the FREEZE latch, and keeps the
  // gain.
  ui.set_freeze_button_state(true);
  test_down[SWITCH_MEDIA] = true;
  r.Tick(2000, true);
  test_down[SWITCH_FREEZE] = true;
  r.Tick(20, true);
  test_down[SWITCH_FREEZE] = test_down[SWITCH_MEDIA] = false;
  r.Tick(50, true);
  CHECK(!ui.freeze_button_state() && !ui.trim_flag());
  CHECK(settings.state().gain == 200);
  // A hold alone acts on release, however long.
  const uint8_t media = settings.state().media;
  test_down[SWITCH_MEDIA] = true;
  r.Tick(3000, true);
  CHECK(settings.state().gain == 200);
  test_down[SWITCH_MEDIA] = false;
  r.Tick(50, true);
  CHECK(settings.state().gain == 0 && settings.state().media == media);
  // In Plaits synth play with Manual start, a slow [A]+FREEZE steps the
  // bank and keeps the synth.
  Rig s(true, true);
  settings.set_synth(SYNTH_PLAITS);
  settings.SaveState();
  s.Reboot(false);
  StartSelfPlay(&s, true);
  const uint8_t bank = settings.FeatureValue(FEATURE_PLAITS_BANK);
  test_down[SWITCH_MEDIA] = true;
  s.Tick(2000, true);
  test_down[SWITCH_FREEZE] = true;
  s.Tick(20, true);
  test_down[SWITCH_FREEZE] = test_down[SWITCH_MEDIA] = false;
  s.Tick(50, true);
  s.Settle();
  CHECK(synth_mode);
  CHECK(settings.FeatureValue(FEATURE_PLAITS_BANK) == (bank + 1) % 3);
}

// A Processor change while frozen keeps the current engine playing until
// FREEZE is released, then fades and switches (#288).
void TestEngineChangeWhileFrozen() {
  test_checker.Start("TestEngineChangeWhileFrozen");
  extern float& reverb_style_gain;
  Rig r(false, false);
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 65535;
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 8000;
  // Grains from the last moment recorded.
  PotsAdc::values_[POTS_ADC_CHANNEL_TIME] = 0;
  const double live = RunSquare(&r, 2400);
  ui.set_freeze_button_state(true);
  const double frozen = RunSquare(&r, 400);
  settings.set_spectral(true);
  SysTick_Handler();
  CHECK(ui.spectral() && !processor.spectral());
  double pending = 1e9;
  for (int i = 0; i < 8; ++i) {
    pending = std::min(pending, RunSquare(&r, 400));
    CHECK(reverb_style_gain == 1.0f && !processor.spectral());
  }
  printf("Engine change while frozen: live %.1f, frozen %.1f, pending %.1f\n",
      live, frozen, pending);
  CHECK(frozen > 1.0 && pending > frozen * 0.25);
  ui.set_freeze_button_state(false);
  for (int i = 0; i < 400 && !processor.spectral(); ++i) {
    RunSquare(&r, 1);
  }
  CHECK(processor.spectral());
  // Back to granular with a FREEZE gate high: spectral plays on, then fades.
  RunSquare(&r, 2000);
  test_freeze_input = true;
  RunSquare(&r, 400);
  settings.set_spectral(false);
  SysTick_Handler();
  pending = 1e9;
  for (int i = 0; i < 8; ++i) {
    pending = std::min(pending, RunSquare(&r, 400));
    CHECK(reverb_style_gain == 1.0f && processor.spectral());
  }
  CHECK(pending > 1.0);
  test_freeze_input = false;
  bool faded = false;
  for (int i = 0; i < 400 && processor.spectral(); ++i) {
    RunSquare(&r, 1);
    faded |= reverb_style_gain == 0.0f;
  }
  CHECK(faded && !processor.spectral());
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 0;
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 32768;
  PotsAdc::values_[POTS_ADC_CHANNEL_TIME] = 32768;
}

// In calibration, holding [A] confirms a step only on release, once.
void TestCalibrationStepOnRelease() {
  test_checker.Start("TestCalibrationStepOnRelease");
  Rig r(false, false);
  r.Settle();
  test_down[SWITCH_ASSIGN] = true;
  r.Advance(20);
  test_down[SWITCH_MEDIA] = true;
  r.Advance(20);
  test_down[SWITCH_ASSIGN] = test_down[SWITCH_MEDIA] = false;
  r.Advance(20);
  CHECK(ui.mode_ == Ui::MODE_CALIBRATION_1);
  test_down[SWITCH_MEDIA] = true;
  r.Advance(2000);
  CHECK(ui.mode_ == Ui::MODE_CALIBRATION_1);
  test_down[SWITCH_MEDIA] = false;
  r.Advance(20);
  CHECK(ui.mode_ == Ui::MODE_CALIBRATION_2);
  r.Advance(2000);
  CHECK(ui.mode_ == Ui::MODE_CALIBRATION_2);
}

// Each channel's scale and offset, to within the CV filter's settling.
bool SameCalibration(const PersistentData& a, const PersistentData& b) {
  for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
    if (fabsf(a.adc_calibration[i].scale - b.adc_calibration[i].scale) >
            1.0e-3f ||
        fabsf(a.adc_calibration[i].offset - b.adc_calibration[i].offset) >
            1.0e-3f) {
      return false;
    }
  }
  return true;
}

// A recalibration out of range is not saved: the stored calibration stays,
// in use too, and all LEDs blink as for a rejected step.
// No flash read, the main loop's longest wait, sees a rejected calibration
// in use (#481).
const PersistentData* rejected_check = NULL;
int rejected_in_use = 0;

void CheckRejectedNotInUse() {
  if (rejected_check &&
      !SameCalibration(settings.persistent_data(), *rejected_check)) {
    ++rejected_in_use;
  }
}

void TestRejectedCalibrationCue() {
  test_checker.Start("TestRejectedCalibrationCue");
  for (int wild = 0; wild < 2; ++wild) {
    Rig r(false, false);
    // DENSITY CV reading 0.2 of the ADC: an offset near the factory one.
    r.cv_patched[CV_ADC_CHANNEL_DENSITY] = true;
    r.cv[CV_ADC_CHANNEL_DENSITY] = 13107;
    r.Settle();
    const PersistentData stored = settings.persistent_data();
    // A DENSITY step whose scale passes, as a calibration with 1 V and 3 V.
    const float u = cv_reader.unscaled_cv(CV_ADC_CHANNEL_DENSITY);
    calibrator.calibrator_[1].Acquire(0, u + 0.2f, 0.2f);
    PersistentData attempt = stored;
    attempt.adc_calibration[CV_ADC_CHANNEL_DENSITY].scale = -2.0f;
    attempt.adc_calibration[CV_ADC_CHANNEL_DENSITY].offset = 0.6f + 2.0f * u;
    // The run's values stay in the calibrator until it completes.
    calibrator.Start();
    if (wild) {
      calibrator.calibration_data_[CV_ADC_CHANNEL_TIME].offset *= 3.0f;
    }
    CHECK(Settings::CalibrationPlausible(attempt, settings.factory_));
    // The last event over a second ago, as after a slow flash rewrite.
    for (int i = 0; i < 400 && ui.queue_.idle_time() <= 1500; ++i) {
      r.Advance(10);
    }
    CHECK(ui.queue_.idle_time() > 1500);
    ui.mode_ = Ui::MODE_CALIBRATION_4;
    rejected_check = wild ? &stored : NULL;
    rejected_in_use = 0;
    TestFlash().on_read = &CheckRejectedNotInUse;
    ui.NextCalibrationStep();
    TestFlash().on_read = NULL;
    rejected_check = NULL;
    CHECK(rejected_in_use == 0);
    CHECK(ui.mode_ == (wild ? Ui::MODE_PANIC : Ui::MODE_NORMAL));
    CHECK(SameCalibration(settings.persistent_data(), wild ? stored : attempt));
    if (wild) {
      r.Advance(500);
      CHECK(ui.mode_ == Ui::MODE_PANIC);
      r.Advance(1000);
      CHECK(ui.mode_ == Ui::MODE_NORMAL);
    }
    Settings loaded;
    CHECK(loaded.Init(false));
    CHECK(SameCalibration(loaded.persistent_data(), wild ? stored : attempt));
  }
}

// A button, or a chord with the first held, pressed and released.
void Press(Rig* r, int first, int second) {
  test_down[first] = true;
  r->Advance(20);
  test_down[second] = true;
  r->Advance(20);
  test_down[first] = test_down[second] = false;
  r->Advance(20);
}

void TestFinalCalibrationPersistence() {
  test_checker.Start("TestFinalCalibrationPersistence");
  typedef beads::ChunkStorage<15, 14, PersistentData, State, OptionsRecord>
      Storage;
  Storage& storage = settings.chunk_storage_;
  const size_t cali_bytes = storage.ChunkSize<PersistentData>();
  // Count operations in an uncut repair followed by recalibration, then
  // cut after each operation, including the State copy before each erase.
  int complete = 0;
  for (int hal = 0; hal < 2; ++hal) {
    bool new_loaded = false;
    for (int cut = -1; cut < complete; ++cut) {
      const int failures = test_checker.failures();
      Rig r(false, false);
      r.cv_patched[CV_ADC_CHANNEL_DENSITY] = true;
      r.cv[CV_ADC_CHANNEL_DENSITY] = 16384;
      r.Settle();

      const uint8_t default_amount = settings.state().assignable_cv_amount[0];
      const uint8_t old_amount = 64;
      const uint8_t new_amount = 192;
      PersistentData measured = settings.factory_;
      measured.adc_calibration[CV_ADC_CHANNEL_TIME].offset += 0.1f;
      *settings.mutable_persistent_data() = measured;
      settings.mutable_state()->assignable_cv_amount[0] = old_amount;
      CHECK(settings.SavePersistentData());

      // Leave the measured CALI only in S14 and a distinct old STAT in S15.
      memset(reinterpret_cast<void*>(storage.chunk_address(0)), 0xff,
          cali_bytes);
      PersistentData mirror;
      State old_state;
      CHECK(storage.ReadChunk(storage.chunk_address(0), &mirror) ==
          Storage::CHUNK_INVALID);
      CHECK(storage.ReadMirror(&mirror) && SameCalibration(mirror, measured));
      CHECK(storage.ReadChunk(storage.chunk_address(1), &old_state) ==
          Storage::CHUNK_VALID && old_state.assignable_cv_amount[0] == old_amount);
      settings.mutable_state()->assignable_cv_amount[0] = new_amount;

      calibrator.Start();
      const float u = cv_reader.unscaled_cv(CV_ADC_CHANNEL_DENSITY);
      calibrator.calibrator_[1].Acquire(0, u + 0.2f, 0.2f);
      PersistentData attempt = measured;
      attempt.adc_calibration[CV_ADC_CHANNEL_DENSITY].scale = -2.0f;
      attempt.adc_calibration[CV_ADC_CHANNEL_DENSITY].offset = 0.6f + 2.0f * u;
      CHECK(Settings::CalibrationPlausible(attempt, settings.factory_));
      CHECK(!SameCalibration(measured, attempt));

      const bool success = cut < 0;
      ui.mode_ = Ui::MODE_CALIBRATION_4;
      const uint32_t operations = TestFlashErases() + test_writes;
      if (!success) {
        if (hal) {
          TestFlashBudget() = cut;
        } else {
          TestFlash().supply_low = cut == 0;
          TestFlash().supply_budget = cut;
        }
      }
      test_down[SWITCH_MEDIA] = true;
      r.Advance(40);
      CHECK(ui.mode_ == Ui::MODE_CALIBRATION_4);
      CHECK(TestFlashErases() + test_writes == operations);
      test_down[SWITCH_MEDIA] = false;
      r.Advance(20);
      const uint32_t done = TestFlashErases() + test_writes - operations;
      if (success) {
        complete = int(done);
      } else {
        CHECK(done == uint32_t(cut));
      }
      CHECK(!hal || success || TestFlashBudget() == 0);
      CHECK(hal || success || TestFlash().supply_low);
      CHECK(ui.mode_ == (success ? Ui::MODE_NORMAL : Ui::MODE_PANIC));
      // The old or the new calibration, the new one once saved; after a
      // failed save, the one in flash.
      CHECK(SameCalibration(settings.persistent_data(), attempt) ||
          (!success && SameCalibration(settings.persistent_data(), measured)));
      PersistentData durable;
      CHECK(success || (settings.ReadPersistentData(&durable) &&
          SameCalibration(settings.persistent_data(), durable)));
      if (!success) {
        for (int phase = 0; phase < 2; ++phase) {
          ui.UpdateLeds();
          const bool lit = system_clock.milliseconds() & 64;
          CHECK((ui.leds_.intensity_[LED_MEDIA_R] != 0) == lit);
          CHECK((ui.leds_.intensity_[LED_MEDIA_G] != 0) == lit);
          CHECK((ui.leds_.intensity_[LED_MEDIA_B] != 0) == lit);
          r.Advance(64);
        }
        r.Advance(372);
        CHECK(ui.mode_ == Ui::MODE_PANIC);
        r.Advance(600);
        CHECK(ui.mode_ == Ui::MODE_NORMAL);
      }
      TestFlashBudget() = -1;
      TestFlashPowerUp();
      r.Reboot(false);
      CHECK(SameCalibration(settings.persistent_data(), attempt) ||
          (!success && SameCalibration(settings.persistent_data(), measured)));
      // Nothing is written at cut 0; once the new one loads, it always does.
      const bool loads_new =
          SameCalibration(settings.persistent_data(), attempt);
      CHECK(cut != 0 || !loads_new);
      CHECK(cut <= 0 || !new_loaded || loads_new);
      new_loaded = new_loaded || (cut >= 0 && loads_new);
      // The old State, or the new one once its copy is in S14: never the
      // defaults (#453).
      const uint8_t amount = settings.state().assignable_cv_amount[0];
      CHECK(success ? amount == new_amount : (amount == old_amount ||
          (cut > 0 && amount == new_amount)));
      CHECK(amount != default_amount || default_amount == old_amount);
      if (test_checker.failures() != failures) {
        printf("Calibration cut after %d operations (%s)\n",
            cut, hal ? "HAL" : "PVD");
      }
    }
  }
}

// The next save rewrites the settings sector, as when it is full.
void RewriteOnNextSave() {
  settings.chunk_storage_.next_state_chunk_index_ = 0xffff;
  settings.SaveState();
}

// Incomplete calibration changes neither live nor saved values (#346),
// including rejected offsets/pitch and exit via the autosave chord.
void TestCalibrationExitResumesNormalization() {
  test_checker.Start("TestCalibrationExitResumesNormalization");
  Rig r(false, false);
  r.Settle();
  Press(&r, SWITCH_ASSIGN, SWITCH_MEDIA);
  CHECK(ui.mode_ == Ui::MODE_CALIBRATION_1);
  Press(&r, SWITCH_ASSIGN, SWITCH_FREEZE);
  r.left = r.right = false;
  r.Settle();
  CHECK(normalization_detector.no_input());
}

void TestUnfinishedCalibrationKept() {
  test_checker.Start("TestUnfinishedCalibrationKept");
  for (int exit = 0; exit < 3; ++exit) {
    Rig r(false, false);
    // Cables left in TIME, PITCH and DENSITY.
    r.cv_patched[CV_ADC_CHANNEL_TIME] = true;
    r.cv_patched[CV_ADC_CHANNEL_PITCH] = true;
    r.cv_patched[CV_ADC_CHANNEL_DENSITY] = true;
    r.cv[CV_ADC_CHANNEL_TIME] = 20000;
    r.cv[CV_ADC_CHANNEL_PITCH] = 40000;
    r.cv[CV_ADC_CHANNEL_DENSITY] = 13107;
    r.Settle();
    const PersistentData stored = settings.persistent_data();
    Press(&r, SWITCH_ASSIGN, SWITCH_MEDIA);
    CHECK(ui.mode_ == Ui::MODE_CALIBRATION_1);
    Press(&r, SWITCH_MEDIA, SWITCH_MEDIA);
    CHECK(ui.mode_ == Ui::MODE_CALIBRATION_2);
    CHECK(fabsf(calibrator.calibration_data_[CV_ADC_CHANNEL_TIME].offset -
        stored.adc_calibration[CV_ADC_CHANNEL_TIME].offset) > 0.1f);
    RewriteOnNextSave();
    if (exit == 0) {
      Press(&r, SWITCH_MEDIA, SWITCH_MEDIA);  // PITCH unchanged: rejected.
    } else if (exit == 1) {
      r.cv[CV_ADC_CHANNEL_PITCH] -= 13107;  // 2 V higher: accepted.
      r.Settle();
      Press(&r, SWITCH_MEDIA, SWITCH_MEDIA);
      CHECK(ui.mode_ == Ui::MODE_CALIBRATION_3);
      CHECK(fabsf(calibrator.calibration_data_[CV_ADC_CHANNEL_PITCH].offset -
          stored.adc_calibration[CV_ADC_CHANNEL_PITCH].offset) > 1.0f);
      Press(&r, SWITCH_MEDIA, SWITCH_MEDIA);
      CHECK(ui.mode_ == Ui::MODE_CALIBRATION_4);
      Press(&r, SWITCH_MEDIA, SWITCH_MEDIA);  // DENSITY unchanged: rejected.
    } else {
      Press(&r, SWITCH_ASSIGN, SWITCH_FREEZE);
      CHECK(ui.mode_ == Ui::MODE_DISPLAY_AUTOSAVE);
    }
    CHECK(exit == 2 || ui.mode_ == Ui::MODE_PANIC);
    CHECK(SameCalibration(settings.persistent_data(), stored));
    RewriteOnNextSave();
    Settings loaded;
    PersistentData mirror;
    CHECK(loaded.Init(false));
    CHECK(SameCalibration(loaded.persistent_data(), stored));
    CHECK(loaded.chunk_storage_.ReadMirror(&mirror));
    CHECK(SameCalibration(mirror, stored));
  }
}

// Runs the factory test's steps up to the last, left to the caller.
void FactoryCalibrationSteps(Rig* r) {
  // Readings that give a calibration within 25% of the factory one.
  for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
    r->cv_patched[i] = true;
    r->cv[i] = 30000;
  }
  r->cv[CV_ADC_CHANNEL_PITCH] = 28000;
  r->cv[CV_ADC_CHANNEL_DENSITY] = 22938;
  r->Settle();
  CHECK(factory_test.Calibrate(3) && factory_test.Calibrate(4));
  r->cv[CV_ADC_CHANNEL_PITCH] -= 13107;
  r->Settle();
  CHECK(factory_test.Calibrate(5) && factory_test.Calibrate(6));
  r->cv[CV_ADC_CHANNEL_DENSITY] -= 13107;
  r->Settle();
}

// A repeated last step saves the same run again. Requests arrive in SysTick;
// the main loop saves.
void TestFactoryCalibrationRepeat() {
  test_checker.Start("TestFactoryCalibrationRepeat");
  Rig r(false, false);
  const PersistentData stored = settings.persistent_data();
  FactoryCalibrationSteps(&r);
  // The request, handled in SysTick, writes nothing: the main loop saves.
  const uint32_t operations = test_writes + TestFlashErases();
  CHECK(factory_test.Calibrate(7));
  CHECK(test_writes + TestFlashErases() == operations);
  CHECK(SameCalibration(settings.persistent_data(), stored));
  MainLoopStep();
  CHECK(test_writes + TestFlashErases() > operations);
  const PersistentData measured = settings.persistent_data();
  CHECK(!SameCalibration(measured, stored));
  CHECK(factory_test.Calibrate(7));
  MainLoopStep();
  CHECK(SameCalibration(settings.persistent_data(), measured));
  Settings loaded;
  CHECK(loaded.Init(false));
  CHECK(SameCalibration(loaded.persistent_data(), measured));
}

PersistentData factory_accepted;
bool factory_reply_durable = false;

void CheckFactoryReply() {
  PersistentData durable;
  factory_reply_durable = settings.ReadPersistentData(&durable) && \
      SameCalibration(durable, factory_accepted);
}

// Over the serial port: the last step replies once the main loop has saved
// what it accepted; a queued or panel restart meanwhile changes nothing.
void TestFactoryCalibrationRestart() {
  test_checker.Start("TestFactoryCalibrationRestart");
  Rig r(false, false);
  const PersistentData stored = settings.persistent_data();
  FactoryCalibrationSteps(&r);
  factory_test.Start();
  TestDebugPortState& port = TestDebugPort();
  memset(&port, 0, sizeof(port));
  port.requests[port.queued++] = (FACTORY_TEST_CALIBRATE << 5) | 7;
  port.requests[port.queued++] = (FACTORY_TEST_CALIBRATE << 5) | 3;
  factory_test.Poll();
  PersistentData& accepted = factory_accepted;
  accepted = stored;
  std::copy(calibrator.calibration_data(),
      calibrator.calibration_data() + CV_ADC_CHANNEL_LAST,
      accepted.adc_calibration);
  CHECK(!SameCalibration(accepted, stored));
  factory_reply_durable = false;
  port.on_reply = &CheckFactoryReply;
  factory_test.Poll();
  CHECK(port.read == 1 && port.replied == 0);
  calibrator.Start();  // The panel's calibration chord.
  MainLoopStep();
  port.on_reply = NULL;
  CHECK(port.replied == 1 && port.replies[0] == 1);
  CHECK(factory_reply_durable);
  CHECK(SameCalibration(settings.persistent_data(), accepted));
  factory_test.Poll();
  CHECK(port.read == 2 && port.replied == 2 && port.replies[1] == 1);
  MainLoopStep();
  Settings loaded;
  CHECK(loaded.Init(false));
  CHECK(SameCalibration(loaded.persistent_data(), accepted));
  // A refused save replies 0, and the calibration in flash stays.
  port.requests[port.queued++] = (FACTORY_TEST_CALIBRATE << 5) | 7;
  factory_test.Poll();
  TestFlash().supply_low = true;
  MainLoopStep();
  TestFlash().supply_low = false;
  CHECK(port.replied == 3 && port.replies[2] == 0);
  Settings kept;
  CHECK(kept.Init(false));
  CHECK(SameCalibration(kept.persistent_data(), accepted));
}

// #347: with the profile refused, nothing can be saved: a recalibration
// shows the rejection blink, and the stored calibration stays in use.
void TestLockedCalibrationCue() {
  test_checker.Start("TestLockedCalibrationCue");
  Rig r(false, false);
  uint8_t block[kProfileSize];
  BuildProfile(block, NULL, 0);
  block[0] ^= 0xff;
  FlashProfile(block);
  r.Reboot(false);
  FlashProfile(factory_profile);
  CHECK(settings.profile_locked() && settings.write_locked());
  r.cv_patched[CV_ADC_CHANNEL_DENSITY] = true;
  r.cv[CV_ADC_CHANNEL_DENSITY] = 13107;
  r.Settle();
  const PersistentData stored = settings.persistent_data();
  const float u = cv_reader.unscaled_cv(CV_ADC_CHANNEL_DENSITY);
  calibrator.Start();
  calibrator.calibrator_[1].Acquire(0, u + 0.19f, 0.2f);  // Not the stored.
  ui.mode_ = Ui::MODE_CALIBRATION_4;
  ui.NextCalibrationStep();
  CHECK(ui.mode_ == Ui::MODE_PANIC);
  CHECK(SameCalibration(settings.persistent_data(), stored));
  Settings loaded;
  CHECK(loaded.Init(false));
  CHECK(SameCalibration(loaded.persistent_data(), stored));
}

// [A]+SEED as a Processor toggle takes the options page's path: it saves,
// fades and swaps the engine both ways, clearing the recording for spectral.
void TestProcessorToggle() {
  test_checker.Start("TestProcessorToggle");
  extern float& reverb_style_gain;
  extern uint8_t delay_buffer_1[];
  Rig r(false, false);
  uint8_t block[kProfileSize];
  BuildProfile(block, NULL, 0);
  MoveAction(block, FEATURE_MONOPHONIC, ACTION_NONE);
  MoveAction(block, FEATURE_PROCESSOR, ACTION_SEED);
  FlashProfile(block);
  r.Reboot(false);
  CHECK(!settings.profile_locked());
  CHECK(settings.profile().Action(ACTION_SEED) == FEATURE_PROCESSOR);
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 65535;
  for (int pass = 0; pass < 2; ++pass) {
    const bool spectral = pass == 0;
    RunSquare(&r, 2400);
    CHECK(processor.spectral() == !spectral);
    bool recorded = false;
    for (size_t i = 0; i < 512 * 1024; ++i) {
      recorded = recorded || delay_buffer_1[i];
    }
    CHECK(recorded || !spectral);
    const uint32_t writes = test_writes;
    bool faded = false;
    for (int step = 0; step < 3; ++step) {
      test_down[SWITCH_MEDIA] = step < 2;
      test_down[SWITCH_SEED] = step == 1;
      for (int i = 0; i < 20; ++i) {
        r.Tick(1, true);
        faded |= reverb_style_gain == 0.0f;
      }
    }
    CHECK(settings.spectral() == spectral && ui.spectral() == spectral);
    CHECK(test_writes == writes + 2);  // One options record, no state.
    CHECK(!settings.state().monophonic_mode);
    for (int i = 0; i < 400 && processor.spectral() != spectral; ++i) {
      RunSquare(&r, 1);
      faded |= reverb_style_gain == 0.0f;
    }
    CHECK(faded && processor.spectral() == spectral);
    if (spectral) {
      bool cleared = true;
      for (size_t i = 0; i < 512 * 1024; ++i) {
        cleared = cleared && delay_buffer_1[i] == 0;
      }
      CHECK(cleared);
    }
  }
  // The saved engine returns after a restart.
  settings.set_spectral(true);
  settings.SaveState();
  r.Reboot(false);
  CHECK(processor.spectral());
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 0;
  FlashProfile(factory_profile);
}

void ConfigureProcessorAction(Rig* r, Switch button, ProcessorMode start,
    bool page) {
  uint8_t block[kProfileSize];
  BuildProfile(block, NULL, 0);
  MoveAction(block, button == SWITCH_SEED ? FEATURE_MONOPHONIC : FEATURE_TRIM,
      ACTION_NONE);
  for (int i = 0; i < block[5]; ++i) {
    uint8_t* entry = block + 16 + 6 * i;
    if (entry[0] == FEATURE_PROCESSOR) {
      entry[2] = start;
      if (!page) {
        entry[3] = 0;
      }
    }
  }
  MoveAction(block, FEATURE_PROCESSOR,
      button == SWITCH_SEED ? ACTION_SEED : ACTION_FREEZE);
  FlashProfile(block);
  r->Reboot(false);
  CHECK(!settings.profile_locked());
  settings.SetFeatureValue(FEATURE_PROCESSOR, start);
  settings.SaveOptions();
  r->Reboot(false);
  r->Settle();
  CHECK(ui.active_processor_ == start);
}

void TestSpectralRoundTrips() {
  test_checker.Start("TestSpectralRoundTrips");
  const ProcessorMode starts[] = {
    PROCESSOR_GRANULAR, PROCESSOR_OLIVERB, PROCESSOR_ABYSS, PROCESSOR_SPECTRAL
  };
  for (int page = 0; page < 2; ++page) {
    for (int chord = 0; chord < 2; ++chord) {
      const Switch button = chord ? SWITCH_FREEZE : SWITCH_SEED;
      for (size_t i = 0; i < sizeof(starts) / sizeof(starts[0]); ++i) {
        Rig r(false, false);
        const ProcessorMode start = starts[i];
        ConfigureProcessorAction(&r, button, start, page);
        const bool boot_spectral = start == PROCESSOR_SPECTRAL;
        const ProcessorMode targets[] = {
          boot_spectral ? PROCESSOR_GRANULAR : PROCESSOR_SPECTRAL, start
        };
        for (int pass = 0; pass < (boot_spectral ? 1 : 2); ++pass) {
          const ProcessorMode target = targets[pass];
          const uint32_t writes = test_writes;
          PressMediaChord(&r, button);
          CHECK(settings.processor_mode() == target);
          CHECK(test_writes == writes + 2);
          CHECK(ui.processor_cue_pending_ && !ui.gestures_.cue_active());
          r.Tick(300, true);
          CHECK(ui.active_processor_ == target && !transition.busy());
          CHECK(!ui.processor_cue_pending_ && ui.gestures_.cue_active());
          const OptionValue expected = FindOptionValue(FEATURE_PROCESSOR, target);
          CHECK(ui.gestures_.cue().pulses == expected.pulses);
          CHECK(ui.leds_.intensity_[LED_MEDIA_R] == expected.color.r);
          CHECK(ui.leds_.intensity_[LED_MEDIA_G] == expected.color.g);
          CHECK(ui.leds_.intensity_[LED_MEDIA_B] == expected.color.b);
          if (target == PROCESSOR_ABYSS) {
            r.Tick(520, true);
            CHECK(ui.leds_.intensity_[LED_MEDIA_R] == 0);
          }
          r.Tick(1100, true);
          const Leds::Color quality = ui.media_palette_[settings.state().media];
          CHECK(ui.leds_.intensity_[LED_MEDIA_R] == quality.r);
          CHECK(ui.leds_.intensity_[LED_MEDIA_G] == quality.g);
        }
        FlashProfile(factory_profile);
      }
    }
  }
}

void TestSpectralRefusals() {
  test_checker.Start("TestSpectralRefusals");
  for (int chord = 0; chord < 2; ++chord) {
    const Switch button = chord ? SWITCH_FREEZE : SWITCH_SEED;
    Rig r(false, false);
    ConfigureProcessorAction(&r, button, PROCESSOR_GRANULAR, true);
    for (int refusal = 0; refusal < 6; ++refusal) {
      if (refusal == 0) {
        ui.set_freeze_button_state(true);
      } else if (refusal == 1) {
        test_freeze_input = true;
      } else if (refusal == 2) {
        ui.mode_ = Ui::MODE_CALIBRATION_1;
      } else if (refusal == 3) {
        ui.mode_ = Ui::MODE_DISPLAY_AUTOSAVE;
      } else if (refusal == 4) {
        test_down[SWITCH_ASSIGN] = true;
        r.Tick(3020, true);
        test_down[SWITCH_ASSIGN] = false;
        r.Tick(20, true);
        CHECK(ui.options_.active());
      } else {
        PressMediaChord(&r, button);
        CHECK(ui.processor_cue_pending_);
      }
      const ProcessorMode before = settings.processor_mode();
      const uint32_t writes = test_writes;
      PressMediaChord(&r, button);
      CHECK(settings.processor_mode() == before && test_writes == writes);
      CHECK(ui.gestures_.cue().pulses == PULSE_DOUBLE);
      CHECK(ui.leds_.intensity_[LED_MEDIA_R] == 255);
      CHECK(ui.leds_.intensity_[LED_MEDIA_G] == 0);
      if (refusal == 5) {
        const uint32_t warning = ui.gestures_.cue_time();
        while (system_clock.milliseconds() - warning < 264) {
          r.Tick(1, true);
        }
        CHECK(ui.active_processor_ == before && !transition.busy());
        CHECK(ui.gestures_.cue_time() == warning);
        CHECK(ui.leds_.intensity_[LED_MEDIA_R] == 255);
      }
      ui.set_freeze_button_state(false);
      test_freeze_input = false;
      ui.mode_ = Ui::MODE_NORMAL;
      r.Tick(400, true);
      CHECK(ui.active_processor_ == before);
    }
    FlashProfile(factory_profile);
  }
}

// Characterization of the transitions and option fan-out before they move
// out of beads.cc: exact block traces, codec call order and setter timing.

// Blocks: P full, D fading, Z held silent, B blanking, U rising, - paused.
// Codec calls: s start, R restart, x stop, p pause, r resume (* gain reset).
struct TransitionTrace {
  std::string blocks;
  int calls;
  int paused;
  bool silent;
};

TransitionTrace* transition_trace = NULL;
// A quarter second of 4 kHz blocks, as beads.cc's kBlockRate / 4.
const int kBlankingBlocks = 1000;

void ObserveCodec(Codec::Call call) {
  if (!transition_trace) {
    return;
  }
  extern volatile bool& codec_fade;
  extern float& reverb_style_gain;
  extern uint8_t active_processor_mode;
  const char letters[] = "sRxpr";
  transition_trace->blocks += ' ';
  transition_trace->blocks += letters[call];
  ++transition_trace->calls;
  // What the pause and the restart frame: synth, engine, quality, mono.
  const int configuration = synth_mode + 2 * processor.spectral() +
      4 * processor.media() + 16 * processor.mono() +
      32 * active_processor_mode;
  if (call == Codec::CALL_PAUSE) {
    // Pauses only once faded: no block is cut at full level.
    CHECK(reverb_style_gain == 0.0f);
    transition_trace->paused = configuration;
  } else if (call == Codec::CALL_RESUME || call == Codec::CALL_RESTART) {
    // Reconfigured while paused, then blanking first.
    CHECK(configuration != transition_trace->paused);
    CHECK(codec_transition_frames == kBlankingBlocks);
    CHECK(!codec_fade);
    if (gain_control.gain_ == 1.0f && gain_control.peak_ == 0.5f &&
        gain_control.time_ == 0) {
      transition_trace->blocks += '*';
    }
  }
  transition_trace->blocks += ' ';
}

void TraceBlock(Rig* r) {
  extern float& reverb_style_gain;
  const float before = reverb_style_gain;
  const int blanking = codec_transition_frames;
  char letter = '-';
  if (codec.callback_) {
    r->Block();
    bool silent = true;
    for (size_t i = 0; i < codec.block_size_; ++i) {
      silent = silent && !r->out[i].l && !r->out[i].r;
    }
    const float after = reverb_style_gain;
    letter = blanking ? 'B' : (after < before ? 'D'
        : (after > before ? 'U' : (after == 0.0f ? 'Z' : 'P')));
    if (letter == 'B' || letter == 'Z') {
      transition_trace->silent = transition_trace->silent && silent;
    }
  }
  transition_trace->blocks += letter;
}

// Main loop, four callbacks and a SysTick per millisecond, as Rig::Tick.
void TraceTick(Rig* r, int milliseconds) {
  while (milliseconds--) {
    MainLoopStep();
    for (int i = 0; i < 4; ++i) {
      TraceBlock(r);
    }
    SysTick_Handler();
  }
}

// Runs of one block letter become "P12"; codec calls stay as they are.
std::string Compress(const std::string& blocks) {
  std::string out;
  size_t i = 0;
  while (i < blocks.size()) {
    if (blocks[i] == ' ') {
      ++i;
      continue;
    }
    size_t j = i + 1;
    if (strchr("PDZBU-", blocks[i])) {
      while (j < blocks.size() && blocks[j] == blocks[i]) {
        ++j;
      }
      char run[16];
      snprintf(run, sizeof(run), "%c%d", blocks[i], int(j - i));
      out += out.empty() ? "" : " ";
      out += run;
    } else {
      while (j < blocks.size() && blocks[j] == '*') {
        ++j;
      }
      out += out.empty() ? "" : " ";
      out += blocks.substr(i, j - i);
    }
    i = j;
  }
  return out;
}

void StartTrace(TransitionTrace* trace) {
  trace->blocks.clear();
  trace->calls = 0;
  trace->paused = -1;
  trace->silent = true;
  transition_trace = trace;
  codec.observer_ = &ObserveCodec;
}

std::string EndTrace(TransitionTrace* trace, const char* name) {
  transition_trace = NULL;
  codec.observer_ = NULL;
  const std::string compressed = Compress(trace->blocks);
  printf("Trace %s: %s\n", name, compressed.c_str());
  CHECK(trace->silent);
  return compressed;
}

// Without the full-level runs at either end, whose length follows the
// normalization probe's phase.
std::string Core(const std::string& trace) {
  size_t begin = trace[0] == 'P' ? trace.find(' ') + 1 : 0;
  size_t end = trace.rfind(' ');
  end = trace[end + 1] == 'P' ? end : trace.size();
  return trace.substr(begin, end - begin);
}

bool SameTrace(const std::string& trace, const char* expected) {
  if (trace != expected) {
    printf("  expected: %s\n", expected);
    return false;
  }
  return true;
}

// Settles until full level with no transition pending for 100 ms.
void Quiet(Rig* r) {
  extern volatile bool& codec_fade;
  extern float& reverb_style_gain;
  r->Settle();
  int quiet = 0;
  for (int i = 0; i < 5000 && quiet < 100; ++i) {
    r->Tick(1, true);
    quiet = reverb_style_gain == 1.0f && !codec_transition_frames &&
        !codec_fade ? quiet + 1 : 0;
  }
  CHECK(quiet == 100);
}

// Fades, codec pause and restart order, synth entry and exit, quality and
// rate changes, the reverb style and Processor changes, block by block.
void TestTransitionTraces() {
  test_checker.Start("TestTransitionTraces");
  extern bool& clouds_style;
  TransitionTrace t;

  // Quality at the same rate: fade, pause, resume, blanking, fade in.
  {
    Rig r(false, false);
    r.audio = 0x10000000;
    Quiet(&r);
    CHECK(processor.media() == Processor::MEDIA_DIGITAL);
    StartTrace(&t);
    settings.mutable_state()->media = Processor::MEDIA_CLEAN_TAPE;
    TraceTick(&r, 300);
    CHECK(SameTrace(EndTrace(&t, "quality"),
        "D41 Z3 p r B1000 U41 P115"));
    CHECK(processor.media() == Processor::MEDIA_CLEAN_TAPE);

    // Another rate restarts the converter.
    Quiet(&r);
    StartTrace(&t);
    settings.mutable_state()->media = Processor::MEDIA_VINTAGE_DIGITAL;
    TraceTick(&r, 300);
    CHECK(SameTrace(EndTrace(&t, "rate"),
        "D41 Z3 p R B1000 U41 P115"));
    CHECK(codec.sample_rate_ == 32000 && codec.block_size_ == 8);

    // Mono: the gain control restarts too.
    Quiet(&r);
    StartTrace(&t);
    r.right = false;
    TraceTick(&r, 600);
    CHECK(SameTrace(Core(EndTrace(&t, "mono")),
        "D41 Z3 p r* B1000 U41"));
    CHECK(processor.mono());

    // FREEZE during the fade postpones the change and fades back in.
    r.right = true;
    Quiet(&r);
    StartTrace(&t);
    settings.mutable_state()->media = Processor::MEDIA_DIGITAL;
    TraceTick(&r, 5);
    test_freeze_input = true;
    TraceTick(&r, 30);
    CHECK(SameTrace(EndTrace(&t, "frozen fade"),
        "D20 U20 P100"));
    CHECK(processor.media() == Processor::MEDIA_VINTAGE_DIGITAL);
    test_freeze_input = false;
    Quiet(&r);
    CHECK(processor.media() == Processor::MEDIA_DIGITAL);
  }

  // The reverb style switches in one silent block, with no codec call.
  for (int synth = 0; synth < 2; ++synth) {
    Rig r(false, synth != 0);
    r.audio = 0x10000000;
    if (synth) {
      r.StartAutomatic();
    }
    Quiet(&r);
    StartTrace(&t);
    settings.set_clouds_style(true);
    TraceTick(&r, 30);
    CHECK(SameTrace(EndTrace(&t, synth ? "synth style" : "style"),
        "P4 D41 Z1 U41 P33"));
    CHECK(clouds_style && t.calls == 0);
  }

  // Granular to spectral and back.
  {
    Rig r(false, false);
    r.audio = 0x10000000;
    Quiet(&r);
    StartTrace(&t);
    settings.set_spectral(true);
    TraceTick(&r, 300);
    CHECK(SameTrace(EndTrace(&t, "spectral"),
        "P4 D41 Z3 p r B1000 U41 P111"));
    CHECK(processor.spectral());
    Quiet(&r);
    StartTrace(&t);
    settings.set_spectral(false);
    TraceTick(&r, 300);
    CHECK(SameTrace(EndTrace(&t, "granular"),
        "P4 D41 Z3 p r B1000 U41 P111"));
    CHECK(!processor.spectral());
  }

  // A Processor change while frozen waits for FREEZE's release.
  {
    Rig r(false, false);
    r.audio = 0x10000000;
    Quiet(&r);
    ui.set_freeze_button_state(true);
    r.Tick(10, true);
    StartTrace(&t);
    settings.set_spectral(true);
    TraceTick(&r, 20);
    ui.set_freeze_button_state(false);
    TraceTick(&r, 300);
    CHECK(SameTrace(EndTrace(&t, "frozen engine"),
        "P80 D41 Z3 p r B1000 U41 P115"));
    CHECK(processor.spectral());
  }

  // Oliverb plays at 32 kHz: a restart from 48 or 24 kHz, a resume at
  // 32 kHz, and a quality change inside Oliverb with no transition at all.
  {
    const Processor::Media media[] = {
      Processor::MEDIA_DIGITAL, Processor::MEDIA_VINTAGE_DIGITAL,
      Processor::MEDIA_DIRTY_TAPE };
    const char* entry[] = { "oliverb from 48k", "oliverb from 32k",
        "oliverb from 24k" };
    const char* exit[] = { "oliverb to 48k", "oliverb to 32k",
        "oliverb to 24k" };
    const char* expected[] = {
        "D41 Z3 p R* B1000 U41", "D41 Z3 p r* B1000 U41",
        "D41 Z3 p R* B1000 U41" };
    for (int m = 0; m < 3; ++m) {
      Rig r(false, false);
      r.audio = 0x10000000;
      settings.mutable_state()->media = media[m];
      Quiet(&r);
      StartTrace(&t);
      settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_OLIVERB);
      TraceTick(&r, 300);
      CHECK(SameTrace(Core(EndTrace(&t, entry[m])), expected[m]));
      CHECK(codec.sample_rate_ == 32000);
      Quiet(&r);
      StartTrace(&t);
      settings.mutable_state()->media = media[(m + 1) % 3];
      TraceTick(&r, 300);
      CHECK(SameTrace(EndTrace(&t, "oliverb quality"), "P1200"));
      CHECK(t.calls == 0 && codec.sample_rate_ == 32000);
      settings.mutable_state()->media = media[m];
      Quiet(&r);
      StartTrace(&t);
      settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_GRANULAR);
      TraceTick(&r, 300);
      CHECK(SameTrace(Core(EndTrace(&t, exit[m])), expected[m]));
      CHECK(codec.sample_rate_ == int(processor.sample_rate()));
    }
  }

  // FREEZE from the panel or the jack holds Oliverb's entry and exit.
  extern uint8_t active_processor_mode;
  for (int jack = 0; jack < 2; ++jack) {
    Rig r(false, false);
    r.audio = 0x10000000;
    Quiet(&r);
    for (int leave = 0; leave < 2; ++leave) {
      if (jack) {
        test_freeze_input = true;
      } else {
        ui.set_freeze_button_state(true);
      }
      r.Tick(10, true);
      StartTrace(&t);
      settings.SetFeatureValue(FEATURE_PROCESSOR,
          leave ? PROCESSOR_GRANULAR : PROCESSOR_OLIVERB);
      TraceTick(&r, 300);
      CHECK(SameTrace(EndTrace(&t, "frozen oliverb"), "P1200"));
      CHECK(active_processor_mode ==
          (leave ? PROCESSOR_OLIVERB : PROCESSOR_GRANULAR));
      test_freeze_input = false;
      ui.set_freeze_button_state(false);
      StartTrace(&t);
      TraceTick(&r, 300);
      CHECK(SameTrace(Core(EndTrace(&t, "released oliverb")),
          "D41 Z3 p R* B1000 U41"));
      CHECK(active_processor_mode ==
          (leave ? PROCESSOR_GRANULAR : PROCESSOR_OLIVERB));
      Quiet(&r);
    }
  }

  // Synth entry 10 s after the inputs empty, and exit when a cable returns.
  for (int plaits = 0; plaits < 2; ++plaits) {
    Rig r(false, true);
    settings.set_synth(plaits ? SYNTH_PLAITS : SYNTH_BEADS);
    ui.LoadOptions();
    Quiet(&r);
    CHECK(!synth_mode);
    synth_mode_start_time = 0;
    RunMainLoop();
    r.Advance(9990);
    StartTrace(&t);
    TraceTick(&r, 300);
    CHECK(SameTrace(EndTrace(&t, plaits ? "plaits entry" : "synth entry"),
        "P40 D41 Z3 p r* B1000 U41 P75"));
    CHECK(synth_mode);
    Quiet(&r);
    PotsAdc::values_[POTS_ADC_CHANNEL_REVERB] = 0;
    StartTrace(&t);
    r.left = true;
    TraceTick(&r, 600);
    CHECK(SameTrace(Core(EndTrace(&t, plaits ? "plaits exit" : "synth exit")),
        "D41 Z3 p r* B1000 U41"));
    CHECK(!synth_mode);
  }

  // Synth entry and exit on request: a MEDIA hold each way.
  {
    Rig r(true, true);
    Quiet(&r);
    StartTrace(&t);
    r.HoldMedia(false);
    TraceTick(&r, 300);
    CHECK(SameTrace(EndTrace(&t, "requested entry"),
        "D41 Z3 p r* B1000 U41 P115"));
    CHECK(synth_mode);
    Quiet(&r);
    StartTrace(&t);
    r.HoldMedia(false);
    TraceTick(&r, 300);
    CHECK(SameTrace(EndTrace(&t, "requested exit"),
        "D41 Z3 p r* B1000 U41 P115"));
    CHECK(!synth_mode);
  }

  // Synth to spectral: the engine change ends synth play.
  {
    Rig r(false, true);
    r.StartAutomatic();
    Quiet(&r);
    StartTrace(&t);
    settings.set_spectral(true);
    TraceTick(&r, 300);
    CHECK(SameTrace(EndTrace(&t, "synth to spectral"),
        "P4 D41 Z3 p r* B1000 U41 P111"));
    CHECK(!synth_mode && processor.spectral());
  }
}

// The fade's level, block by block, on a dry signal.
void TestTransitionFadeLevels() {
  test_checker.Start("TestTransitionFadeLevels");
  extern float& reverb_style_gain;
  Rig r(false, false);
  r.audio = 0x20000000;
  r.Settle();
  r.Block();
  const double steady = fabs(double(r.out[codec.block_size_ - 1].l));
  CHECK(steady > 1.0e8);
  settings.mutable_state()->media = Processor::MEDIA_CLEAN_TAPE;
  MainLoopStep();
  int fading = 0;
  float gain = 1.0f;
  while (reverb_style_gain > 0.0f && fading < 100) {
    r.Block();
    ++fading;
    // The gain ramps across the block: one step in from the last block's.
    const double first = fabs(double(r.out[0].l));
    const double last = fabs(double(r.out[codec.block_size_ - 1].l));
    const float ramp = gain + (reverb_style_gain - gain) / codec.block_size_;
    CHECK(fabs(first - steady * ramp) < steady * 0.01);
    CHECK(fabs(last - steady * reverb_style_gain) < steady * 0.01);
    CHECK(reverb_style_gain == std::max(0.0f, gain - 0.025f));
    gain = reverb_style_gain;
  }
  // 1 - 40 * 0.025 in float is just above zero: one more step.
  CHECK(fading == 41);
  MainLoopStep();
  CHECK(codec_transition_frames == kBlankingBlocks);
  for (int i = 0; i < kBlankingBlocks; ++i) {
    r.Block();
  }
  int rising = 0;
  gain = 0.0f;
  while (reverb_style_gain < 1.0f && rising < 100) {
    r.Block();
    ++rising;
    const float next = std::min(1.0f, gain + 0.025f);
    const float ramp = gain + (next - gain) / codec.block_size_;
    const double first = fabs(double(r.out[0].l));
    const double last = fabs(double(r.out[codec.block_size_ - 1].l));
    CHECK(reverb_style_gain == next);
    CHECK(fabs(first - steady * ramp) < steady * 0.01);
    CHECK(fabs(last - steady * next) < steady * 0.01);
    gain = next;
  }
  CHECK(rising == 41);
}

// Each option's setter tick: main loop (frozen or blanking too), SysTick then
// the next callback, or power-on only.
void TestOptionFanOut() {
  test_checker.Start("TestOptionFanOut");
  Rig r(false, false);
  r.Settle();
  // The factory profile fades a delay-mode SEED latch (#183); start from Off.
  CHECK(processor.delay_controller_.timing_gain_ !=
      DelayController::TIMING_FADE_OFF);
  settings.SetFeatureValue(FEATURE_SEED_LATCH_FADE, 0);
  MainLoopStep();

  // Main loop: one pass applies them, even while frozen or blanking. SEED
  // latch and TIME scan come from the page, which SysTick publishes first.
  for (int pass = 0; pass < 3; ++pass) {
    if (pass == 1) {
      ui.set_freeze_button_state(true);
    } else if (pass == 2) {
      ui.set_freeze_button_state(false);
      codec_transition_frames = 10;
    }
    for (int value = 1; value >= 0; --value) {
      settings.SetFeatureValue(FEATURE_SEED_LATCH, value ? 2 : 0);
      settings.SetFeatureValue(FEATURE_ATTENUATION, value);
      settings.SetFeatureValue(FEATURE_TIME_SCAN, value);
      settings.SetFeatureValue(FEATURE_SEED_LATCH_FADE, value);
      settings.SetFeatureValue(FEATURE_PLAITS_BANK, value ? 2 : 0);
      CHECK(seed_latch_mode == (value ? 0 : 2));
      CHECK(gain_control.attenuation_ == !value);
      CHECK(bool(processor.options_ & Processor::OPTION_FLAG_TIME_SCAN) ==
          !value);
      CHECK((processor.delay_controller_.timing_gain_ !=
          DelayController::TIMING_FADE_OFF) == !value);
      CHECK(plaits_synth.first_model_ == (value ? 8 : 0));
      SysTick_Handler();
      CHECK(seed_latch_mode == (value ? 0 : 2));
      CHECK(bool(processor.options_ & Processor::OPTION_FLAG_TIME_SCAN) ==
          !value);
      MainLoopStep();
      CHECK(seed_latch_mode == (value ? 2 : 0));
      CHECK(gain_control.attenuation_ == bool(value));
      CHECK(bool(processor.options_ & Processor::OPTION_FLAG_TIME_SCAN) ==
          bool(value));
      CHECK((processor.delay_controller_.timing_gain_ !=
          DelayController::TIMING_FADE_OFF) == bool(value));
      // Bank 2 starts at model 0, bank 0 at model 8.
      CHECK(plaits_synth.first_model_ == (value ? 0 : 8));
    }
  }
  codec_transition_frames = 0;
  r.Settle();

  // Modulation display: only with the pitch notch or live assign shown.
  r.cv_patched[CV_ADC_CHANNEL_ASSIGN] = true;
  r.cv[CV_ADC_CHANNEL_ASSIGN] = 20000;
  r.Settle();
  ui.assign_modulation_ = -9.0f;
  MainLoopStep();
  CHECK(ui.assign_modulation_ == -9.0f);
  const ProfileFeature shown[] = { FEATURE_PITCH_NOTCH, FEATURE_LIVE_ASSIGN };
  for (int i = 0; i < 2; ++i) {
    settings.SetFeatureValue(shown[i], 1);
    ui.assign_modulation_ = -9.0f;
    MainLoopStep();
    CHECK(ui.assign_modulation_ == cv_reader.cv(CV_ADC_CHANNEL_ASSIGN));
    settings.SetFeatureValue(shown[i], 0);
  }
  r.cv_patched[CV_ADC_CHANNEL_ASSIGN] = false;
  r.Settle();

  // UI options: SysTick reads them, the next callback applies them.
  DelayGranularPlayer& player =
      processor.processor_digital_.granular_player_;
  settings.set_output_limiter_mode(OUTPUT_LIMITER_FAST);
  settings.set_pitch_scale(PitchScale(1));
  settings.set_random_intervals(RandomIntervals(1));
  settings.set_delay_mode(DELAY_MODE_NEVER);
  settings.set_evolving_feedback(true);
  settings.set_attack_mode(ATTACK_MODE_SNAP);
  settings.set_stereo_width(StereoWidth(2));
  settings.set_diffusion(0.5f);
  // Diffusion is read from the settings in the callback; the rest wait for
  // SysTick to publish them.
  r.Block();
  CHECK(processor.diffusion_ == settings.diffusion());
  processor.set_diffusion(0.0f);
  CHECK(processor.output_limiter_mode_ != OUTPUT_LIMITER_FAST);
  CHECK(player.pitch_scale_ == PITCH_SCALE_OFF && !player.random_intervals_);
  CHECK(processor.delay_mode_ == DELAY_MODE_AUTO);
  CHECK(!processor.evolving_feedback_ && !player.width_enabled_);
  CHECK(processor.attack_input()->mode() == ATTACK_MODE_OFF);
  SysTick_Handler();
  CHECK(processor.output_limiter_mode_ != OUTPUT_LIMITER_FAST);
  CHECK(player.pitch_scale_ == PITCH_SCALE_OFF && !player.random_intervals_);
  CHECK(processor.delay_mode_ == DELAY_MODE_AUTO);
  CHECK(!processor.evolving_feedback_ && !player.width_enabled_);
  CHECK(processor.attack_input()->mode() == ATTACK_MODE_OFF);
  CHECK(processor.diffusion_ == 0.0f);
  r.Block();
  CHECK(processor.output_limiter_mode_ == OUTPUT_LIMITER_FAST);
  CHECK(synth.output_limiter_mode_ == OUTPUT_LIMITER_FAST);
  CHECK(player.pitch_scale_ == PitchScale(1) && player.random_intervals_);
  CHECK(processor.delay_mode_ == DELAY_MODE_NEVER);
  CHECK(processor.evolving_feedback_ && player.width_enabled_);
  CHECK(processor.attack_input()->mode() == ATTACK_MODE_SNAP);
  CHECK(processor.diffusion_ == settings.diffusion());
  CHECK(processor.diffusion_ > 0.49f && processor.diffusion_ < 0.51f);

  // Blanking and held-silent blocks return early: nothing reaches the DSP.
  settings.set_pitch_scale(PitchScale(2));
  codec_transition_frames = 2;
  SysTick_Handler();
  r.Block();
  r.Block();
  CHECK(player.pitch_scale_ == PitchScale(1));
  r.Block();
  CHECK(player.pitch_scale_ == PitchScale(2));
  extern float& reverb_style_gain;
  settings.set_clouds_style(true);
  SysTick_Handler();
  for (int i = 0; i < 41; ++i) {
    r.Block();
  }
  CHECK(reverb_style_gain == 0.0f);
  settings.set_pitch_scale(PitchScale(1));
  SysTick_Handler();
  r.Block();  // Held silent: the style switches, nothing else is applied.
  CHECK(player.pitch_scale_ == PitchScale(2));
  r.Block();
  CHECK(player.pitch_scale_ == PitchScale(1));
  settings.set_clouds_style(false);
  r.Settle();

  // Resonator: SysTick previews the page; main publishes controls and bound.
  // Material and Ring time only apply while it is on.
  settings.SetFeatureValue(FEATURE_RESONATOR_MATERIAL, 3);
  SysTick_Handler();
  CHECK(!processor.resonator_controls_set_);
  settings.SetFeatureValue(FEATURE_RESONATOR, RESONATOR_AFTER_GRAINS);
  MainLoopStep();
  CHECK(!(processor.options_ & Processor::OPTION_FLAG_RESONATOR_GRAINS));
  SysTick_Handler();
  CHECK(!processor.resonator_controls_set_);
  CHECK(!(processor.options_ & Processor::OPTION_FLAG_RESONATOR_GRAINS));
  MainLoopStep();
  CHECK(processor.resonator_controls_set_);
  CHECK(processor.resonator_controls_.structure ==
      kResonatorMaterials[3].structure);
  CHECK(processor.options_ & Processor::OPTION_FLAG_RESONATOR_GRAINS);
  settings.SetFeatureValue(FEATURE_RESONATOR_RING, 3);
  SysTick_Handler();
  MainLoopStep();
  CHECK(processor.resonator_controls_.damping == kResonatorRingTimes[3]);
  settings.SetFeatureValue(FEATURE_RESONATOR, RESONATOR_OFF);
  SysTick_Handler();
  MainLoopStep();
  CHECK(!(processor.options_ & Processor::OPTION_FLAG_RESONATOR_GRAINS));
  r.Settle();

  // Power-on choices: runtime changes wait for the next power-on.
  const uint8_t boot[] = {
    FEATURE_PITCH_LAW, 1, FEATURE_MIX_LAW, 1, FEATURE_REVERB_INPUT, 1,
    FEATURE_GRAIN_STEALING, 1, FEATURE_UNITY_FEEDBACK, 1,
    FEATURE_DELAY_CROSSFADE, 1
  };
  const size_t count = sizeof(boot) / 2;
  for (size_t i = 0; i < count; ++i) {
    settings.SetFeatureValue(ProfileFeature(boot[2 * i]), boot[2 * i + 1]);
  }
  const uint8_t options = processor.options_;
  const PotChannel::Law law =
      cv_reader.pot_channel_[POTS_ADC_CHANNEL_PITCH].law_;
  const int threshold = player.simple_scheduler_threshold_;
  r.Settle();
  CHECK(processor.options_ == options);
  CHECK(cv_reader.pot_channel_[POTS_ADC_CHANNEL_PITCH].law_ == law);
  CHECK(player.simple_scheduler_threshold_ == threshold);
  BootWithProfile(&r, boot, count);
  CHECK(cv_reader.pot_channel_[POTS_ADC_CHANNEL_PITCH].law_ ==
      PotChannel::LAW_DETUNE_SMOOTH);
  CHECK(processor.options_ == (Processor::OPTION_FLAG_GENTLE_MIX |
      Processor::OPTION_FLAG_REVERB_ON_GRAINS |
      Processor::OPTION_FLAG_UNITY_FEEDBACK |
      Processor::OPTION_FLAG_DELAY_CROSSFADE));
  CHECK(player.simple_scheduler_threshold_ != threshold);
}

// Opens the options pages with [M] held 3 s, then taps to a page.
void OpenOptionsPage(Rig* r, int page) {
  test_down[SWITCH_ASSIGN] = true;
  r->Tick(3010, true);
  test_down[SWITCH_ASSIGN] = false;
  r->Tick(20, true);
  while (page--) {
    test_down[SWITCH_ASSIGN] = true;
    r->Tick(20, true);
    test_down[SWITCH_ASSIGN] = false;
    r->Tick(20, true);
  }
  CHECK(ui.options_.stage() == Options::STAGE_EDITING);
}

// SEED latch and TIME scan follow their page while it is open, as the other
// page settings do; the page's save then keeps them.
void TestPagePreviewSeedLatchAndTimeScan() {
  test_checker.Start("TestPagePreviewSeedLatchAndTimeScan");
  Rig r(false, false);
  r.Settle();
  CHECK(seed_latch_mode == 0);
  // Page 4, DRY/WET fully clockwise: Add.
  OpenOptionsPage(&r, 3);
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 65535;
  r.Tick(100, true);
  CHECK(ui.options_.Value(FEATURE_SEED_LATCH) == 3);
  CHECK(settings.FeatureValue(FEATURE_SEED_LATCH) == 0);
  CHECK(seed_latch_mode == 3);
  r.Tick(1100, true);
  CHECK(settings.FeatureValue(FEATURE_SEED_LATCH) == 3);
  CHECK(seed_latch_mode == 3);

  // TIME scan on page 6, FEEDBACK, in a profile.
  uint8_t block[kProfileSize];
  const uint8_t scan[] = { FEATURE_TIME_SCAN, 0 };
  BuildProfile(block, scan, 1);
  uint8_t* entry = block + 16 + 6 * (block[5] - 1);
  CHECK(entry[0] == FEATURE_TIME_SCAN);
  entry[1] = PROFILE_ADJUSTABLE;
  entry[3] = 16;
  const size_t size = 16 + 6 * block[5];
  const uint32_t crc = Profile::Crc32(block, size);
  for (size_t i = 0; i < 4; ++i) {
    block[size + i] = crc >> (8 * i);
  }
  FlashProfile(block);
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 0;
  r.Reboot(false);
  FlashProfile(factory_profile);
  r.Settle();
  CHECK(settings.profile().Page(16) == FEATURE_TIME_SCAN);
  CHECK(!(processor.options_ & Processor::OPTION_FLAG_TIME_SCAN));
  OpenOptionsPage(&r, 5);
  CHECK(ui.options_.page() == 5);
  PotsAdc::values_[POTS_ADC_CHANNEL_FEEDBACK] = 65535;
  r.Tick(100, true);
  CHECK(ui.options_.Value(FEATURE_TIME_SCAN) == 1);
  CHECK(settings.FeatureValue(FEATURE_TIME_SCAN) == 0);
  CHECK(processor.options_ & Processor::OPTION_FLAG_TIME_SCAN);
  r.Tick(1100, true);
  CHECK(settings.FeatureValue(FEATURE_TIME_SCAN) == 1);
  CHECK(processor.options_ & Processor::OPTION_FLAG_TIME_SCAN);
  PotsAdc::values_[POTS_ADC_CHANNEL_FEEDBACK] = 0;
}

// Previewing another Reverb character does not fade the dedicated engines.
void TestDedicatedReverbPreview() {
  test_checker.Start("TestDedicatedReverbPreview");
  const ProcessorMode modes[] = { PROCESSOR_ABYSS, PROCESSOR_RESONESTOR };
  for (int m = 0; m < 2; ++m) {
    Rig r(false, false);
    r.audio = 0x10000000;
    PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 0;
    PotsAdc::values_[POTS_ADC_CHANNEL_REVERB] = 0;
    settings.SetFeatureValue(FEATURE_PROCESSOR, modes[m]);
    r.Settle();
    OpenOptionsPage(&r, 1);
    std::vector<int32_t> peaks;
    r.peaks = &peaks;
    // Stock to Clouds-style and back, shown live while the page is open.
    const int knob[] = { 24000, 0 };
    for (int i = 0; i < 2; ++i) {
      PotsAdc::values_[POTS_ADC_CHANNEL_REVERB] = knob[i];
      r.Tick(100, true);
      CHECK(ui.options_.Value(FEATURE_REVERB) == (i ? 0 : REVERB_CLOUDS));
      CHECK(ui.clouds_style() == !i);
    }
    r.peaks = NULL;
    CHECK(*std::min_element(peaks.begin(), peaks.end()) > (1 << 24));
  }
}

void AbyssMixes(float cv, float* mix);

float AbyssMix(Ui::MixParameter parameter, float cv) {
  float mix[Ui::MIX_PARAMETER_LAST];
  AbyssMixes(cv, mix);
  return mix[parameter];
}

void TestAbyssAssignFallback() {
  test_checker.Start("TestAbyssAssignFallback");
  for (int target = 1; target <= 2; ++target) {
    Rig r(false, false);
    r.cv_patched[CV_ADC_CHANNEL_ASSIGN] = true;
    r.Settle();
    test_down[SWITCH_MEDIA] = true;
    r.Tick(20, true);
    PotsAdc::values_[target == 1 ? POTS_ADC_CHANNEL_DRY_WET
        : POTS_ADC_CHANNEL_REVERB] = 45000;
    r.Tick(100, true);
    test_down[SWITCH_MEDIA] = false;
    r.Tick(20, true);
    for (int i = 0; i < 3; ++i) {
      TapAssign(&r);
    }
    CHECK(target == 1 ? settings.width_assigned()
        : settings.diffusion_assigned());

    for (int engine = 0; engine < 2; ++engine) {
      const ProcessorMode wanted = engine == 0 ? PROCESSOR_ABYSS
          : PROCESSOR_GRANULAR;
      // The factory profile reopens options on the previous page.
      OpenOptionsPage(&r, engine == 0 ? 2 : 0);
      CHECK(ui.options_.page() == 2);
      // Abyss is the fourth of five positions; the Resonestor is the last.
      PotsAdc::values_[POTS_ADC_CHANNEL_FEEDBACK] = engine == 0 ? 46000 : 0;
      r.Tick(1500, true);
      CHECK(settings.processor_mode() == wanted);
      const uint32_t writes = test_writes;
      const uint32_t erases = TestFlashErases();
      test_down[SWITCH_MEDIA] = true;
      r.Tick(20, true);
      test_down[SWITCH_MEDIA] = false;
      r.Tick(20, true);
      r.Settle();
      CHECK(ui.active_processor_ == wanted);
      CHECK(target == 1 ? settings.width_assigned()
          : settings.diffusion_assigned());
      CHECK(test_writes == writes && TestFlashErases() == erases);

      if (wanted == PROCESSOR_ABYSS) {
        float gravity[2];
        for (int step = 0; step < 2; ++step) {
          r.cv[CV_ADC_CHANNEL_ASSIGN] = step ? 10000 : 32768;
          r.Tick(100, true);
          const float cv = cv_reader.cv(CV_ADC_CHANNEL_ASSIGN) - 0.002f;
          CHECK(step == 0 || cv > 0.6f);
          gravity[step] = AbyssMix(Ui::MIX_PARAMETER_FEEDBACK, cv);
        }
        CHECK(gravity[1] > gravity[0] + 0.6f);
        CHECK(ui.leds_.intensity_[LED_ASSIGN_1] > 0);
        CHECK(ui.leds_.intensity_[LED_ASSIGN_2] == 0);
        CHECK(ui.leds_.intensity_[LED_ASSIGN_3] == 0);
        const uint32_t before_taps = test_writes;
        for (int tap = 1; tap <= 4; ++tap) {
          TapAssign(&r);
          CHECK(target == 1 ? settings.width_assigned()
              : settings.diffusion_assigned());
          const int destination = tap % 3;
          for (int knob = 0; knob < 3; ++knob) {
            CHECK((ui.leds_.intensity_[LED_ASSIGN_1 + knob] > 0) ==
                (knob == destination));
            const Ui::MixParameter parameter = Ui::MixParameter(knob);
            CHECK((AbyssMix(parameter, 0.25f) > AbyssMix(parameter, 0)) ==
                (knob == destination));
          }
        }
        CHECK(test_writes == before_taps);
      }
    }

    r.Reboot(false);
    r.Settle();
    CHECK(ui.active_processor_ == PROCESSOR_GRANULAR);
    CHECK(target == 1 ? settings.width_assigned()
        : settings.diffusion_assigned());
  }
}

void EditAbyssRouting() {
  State* state = settings.mutable_state();
  state->assignable_cv_destination = 0;
  state->assignable_cv_amount[0] = 0;
  state->assignable_cv_amount[1] = 255;
  state->assignable_cv_amount[2] = 64;
}

// A SysTick edit that lands while the routing is read waits for the read.
void TestAbyssRoutingSnapshot() {
  test_checker.Start("TestAbyssRoutingSnapshot");
  Rig r(false, false);
  State* state = settings.mutable_state();
  state->assignable_cv_destination = 3;
  float before[Ui::MIX_PARAMETER_LAST];
  float during[Ui::MIX_PARAMETER_LAST];
  AbyssMixes(0.5f, before);
  TestArrivingInterrupt() = &EditAbyssRouting;
  AbyssMixes(0.5f, during);
  CHECK(!TestArrivingInterrupt());
  CHECK(state->assignable_cv_destination == 0);
  CHECK(!memcmp(before, during, sizeof(before)));
  TestArrivingInterrupt() = 0;
}

float AbyssPitchPosition();

// The controls ProcessAbyss hands to Abyss, through the linker's --wrap.
Abyss::Controls abyss_controls;

#define ABYSS_PROCESS \
    _ZN5beads5Abyss7ProcessERKNS0_8ControlsEPKbPKNS_5FrameIfEEPS7_m

#define WRAP_(name) __wrap_##name
#define REAL_(name) __real_##name
#define WRAP(name) WRAP_(name)
#define REAL(name) REAL_(name)

extern "C" void REAL(ABYSS_PROCESS)(Abyss*, const Abyss::Controls&,
    const bool*, const FloatFrame*, FloatFrame*, size_t);

extern "C" void WRAP(ABYSS_PROCESS)(Abyss* abyss, const Abyss::Controls& c,
    const bool* freeze, const FloatFrame* in, FloatFrame* out, size_t size) {
  abyss_controls = c;
  REAL(ABYSS_PROCESS)(abyss, c, freeze, in, out, size);
}

// TIME, SIZE, SHAPE and PITCH attenurandomizers move smoothly (#569).
void TestAbyssRandomWalk() {
  test_checker.Start("TestAbyssRandomWalk");
  float Abyss::Controls::*const control[4] = { &Abyss::Controls::room,
      &Abyss::Controls::decay, &Abyss::Controls::drift,
      &Abyss::Controls::pitch };
  const PotsAdcChannel amount[4] = { POTS_ADC_CHANNEL_TIME_AMOUNT,
      POTS_ADC_CHANNEL_SIZE_AMOUNT, POTS_ADC_CHANNEL_SHAPE_AMOUNT,
      POTS_ADC_CHANNEL_PITCH_AMOUNT };
  const CvAdcChannel cv[4] = { CV_ADC_CHANNEL_TIME, CV_ADC_CHANNEL_SIZE,
      CV_ADC_CHANNEL_SHAPE, CV_ADC_CHANNEL_PITCH };
  extern uint8_t active_processor_mode;
  // Unpatched CW, unpatched CCW, CV with CCW; then CV with CW.
  for (int pass = 0; pass < 4; ++pass) {
    Rig r(false, false);
    for (int i = 0; i < 4; ++i) {
      r.cv_patched[cv[i]] = pass >= 2;
      r.cv[cv[i]] = 26000;
      PotsAdc::values_[amount[i]] = pass == 0 || pass == 3 ? 65535 : 0;
    }
    r.Settle();
    settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_ABYSS);
    r.Settle();
    CHECK(active_processor_mode == PROCESSOR_ABYSS);
    float previous[4], low[4], high[4], step[4] = { 0 };
    // Eight seconds: two periods of the slow walk.
    for (int block = 0; block < 32000; ++block) {
      r.Block();
      for (int i = 0; i < 4; ++i) {
        const float value = abyss_controls.*control[i];
        // max() and min() would drop a NaN.
        CHECK(value >= -1.0f && value <= 1.0f);
        if (!block) {
          previous[i] = low[i] = high[i] = value;
        }
        step[i] = std::max(step[i], fabsf(value - previous[i]));
        low[i] = std::min(low[i], value);
        high[i] = std::max(high[i], value);
        previous[i] = value;
      }
    }
    for (int i = 0; i < 4; ++i) {
      CHECK(step[i] < 0.01f);
      if (pass < 3) {
        CHECK(high[i] - low[i] > 0.1f);
      } else {
        // Clockwise, the CV is only attenuated, as before.
        CHECK(high[i] - low[i] < 1e-4f);
        const float offset = cv_reader.pot(amount[i]) * cv_reader.cv(cv[i]);
        CHECK(fabsf(offset) > 0.05f);
        float expected = 0.5f + offset;
        CONSTRAIN(expected, 0.0f, 1.0f);
        if (i == 3) {
          // PITCH: the CV in semitones.
          expected = AbyssPitchPosition() + offset / 24.0f;
        }
        CHECK(fabsf(previous[i] - expected) < 0.01f);
      }
    }
  }
}

// PITCH's knob and walk add up to twice Abyss' range: the position stays in it.
void TestAbyssPitchRange() {
  test_checker.Start("TestAbyssPitchRange");
  for (int end = 0; end < 2; ++end) {
    Rig r(false, false);
    PotsAdc::values_[POTS_ADC_CHANNEL_PITCH] = end ? 65535 : 0;
    PotsAdc::values_[POTS_ADC_CHANNEL_PITCH_AMOUNT] = 65535;
    r.Settle();
    settings.SetFeatureValue(FEATURE_PROCESSOR, PROCESSOR_ABYSS);
    r.Settle();
    float low = 0.0f;
    float high = 0.0f;
    for (int block = 0; block < 32000; ++block) {
      r.Block();
      // max() and min() would drop a NaN.
      CHECK(fabsf(abyss_controls.pitch) <= 1.0f);
      low = std::min(low, abyss_controls.pitch);
      high = std::max(high, abyss_controls.pitch);
    }
    // The walk reaches the knob's end.
    CHECK(end ? high == 1.0f : low == -1.0f);
    CHECK(low >= -1.0f && high <= 1.0f);
  }
}

// Hours without a grain: each audio block keeps every grain interval in range.
void TestGrainIntervalLimit() {
  test_checker.Start("TestGrainIntervalLimit");
  Rig r(false, false);
  r.Settle();
  CHECK(!synth_mode && !processor.spectral());
  // DENSITY at noon starts no grain.
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 32768;
  r.Tick(100, true);
  DelayGranularPlayer* players[] = {
    &processor.processor_digital_.granular_player_,
    &processor.processor_vintage_digital_.granular_player_,
    &processor.processor_clean_tape_.granular_player_,
    &processor.processor_dirty_tape_.granular_player_
  };
  for (int i = 0; i < 4; ++i) {
    players[i]->grain_interval_ = INT_MAX - 64;
  }
  r.Tick(10, true);
  int longest = 0;
  for (int i = 0; i < 4; ++i) {
    CHECK(players[i]->grain_interval_ <= kMaxGrainInterval +
        int(kMaxCodecBlockSize));
    longest = std::max(longest, players[i]->grain_interval_);
  }
  CHECK(longest > kMaxGrainInterval);

  Rig s(false, true);
  s.StartAutomatic();
  CHECK(synth_mode);
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 32768;
  s.Tick(100, true);
  WavetableGranularPlayer* player = &synth.wavetable_granular_player_;
  player->grain_interval_ = INT_MAX - 64;
  s.Tick(10, true);
  CHECK(player->grain_interval_ > kMaxGrainInterval);
  CHECK(player->grain_interval_ <= kMaxGrainInterval +
      int(kMaxCodecBlockSize));
}

// Feature 61 (#254 grain source): boots with one Plaits voice into the grains
// and Synth on Plaits, with no input.
void BootVoice(Rig* r, int synth_engine = SYNTH_PLAITS, int feature = 1) {
  settings.set_synth(synth_engine);
  settings.SaveState();
  const uint8_t pair[] = { FEATURE_GRAIN_VOICE, uint8_t(feature) };
  BootWithProfile(r, pair, 1);
  CHECK(settings.FeatureValue(FEATURE_GRAIN_VOICE) == feature);
}

void StartVoice(Rig* r) {
  BootVoice(r);
  r->StartAutomatic();
  CHECK(grain_voice_playing && !synth_mode);
}

// The largest output magnitude over some blocks.
int32_t Loudness(Rig* r, int blocks) {
  int32_t peak = 0;
  for (int i = 0; i < blocks; ++i) {
    r->Block();
    for (size_t j = 0; j < codec.block_size_; ++j) {
      peak = std::max(peak, std::abs(r->out[j].l / 2));
    }
  }
  return peak;
}

bool TapeSilent() {
  extern uint8_t delay_buffer_1[];
  extern uint8_t delay_buffer_2[];
  for (size_t i = 0; i < 512 * 1024; ++i) {
    if (delay_buffer_1[i]) {
      return false;
    }
  }
  for (size_t i = 0; i < 256 * 1024; ++i) {
    if (delay_buffer_2[i]) {
      return false;
    }
  }
  return true;
}

void TapeMark() {
  extern uint8_t delay_buffer_2[];
  memset(delay_buffer_2, 0x55, 256 * 1024);
}

void PressFreeze(Rig* r) {
  test_down[SWITCH_FREEZE] = true;
  r->Tick(10, true);
  test_down[SWITCH_FREEZE] = false;
  r->Tick(10, true);
}

void Chord(Rig* r, int partner) {
  test_down[SWITCH_MEDIA] = true;
  r->Tick(10, true);
  test_down[partner] = true;
  r->Tick(10, true);
  test_down[partner] = test_down[SWITCH_MEDIA] = false;
  r->Tick(10, true);
}

// The voice replaces the six voices; the tape is cleared and records it in
// mono Sunny tape, the saved quality unchanged and restored on exit.
void TestGrainVoiceEntryAndExit() {
  test_checker.Start("TestGrainVoiceEntryAndExit");
  Rig r(false, true);
  BootVoice(&r);
  settings.mutable_state()->media = Processor::MEDIA_DIGITAL;
  settings.SaveState();
  r.Settle();
  CHECK(!grain_voice_playing && processor.media() == Processor::MEDIA_DIGITAL);
  TapeMark();
  r.Advance(10001);
  CHECK(grain_voice_playing && !synth_mode);
  CHECK(processor.media() == Processor::MEDIA_CLEAN_TAPE && processor.mono());
  CHECK(codec.callback_ == &ProcessGrainVoice);
  CHECK(settings.state().media == Processor::MEDIA_DIGITAL);
  CHECK(TapeSilent());
  r.Settle();
  // Dry: the voice itself, then recorded on the tape.
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 0;
  r.Tick(200, true);
  CHECK(Loudness(&r, 400) > 100000000);
  CHECK(!TapeSilent());
  r.left = true;
  r.Settle();
  CHECK(!grain_voice_playing && !synth_mode);
  CHECK(processor.media() == Processor::MEDIA_DIGITAL);
  CHECK(codec.callback_ == &Process);
  CHECK(TapeSilent());
  CHECK(settings.state().media == Processor::MEDIA_DIGITAL);

  // Control: off, the six voices play as before.
  Rig stock(false, true);
  BootVoice(&stock, SYNTH_PLAITS, 0);
  stock.StartAutomatic();
  CHECK(synth_mode && !grain_voice_playing);
  CHECK(codec.callback_ == &Process);
  // Control: with the profile value on, the wavetable synth is untouched.
  Rig wavetable(false, true);
  BootVoice(&wavetable, SYNTH_BEADS);
  wavetable.StartAutomatic();
  CHECK(synth_mode && !grain_voice_playing);
}

// SHAPE is the voice's TIMBRE and PITCH its root; the grains keep a fixed
// envelope and only the attenurandomizer's scatter.
void TestGrainVoiceControls() {
  test_checker.Start("TestGrainVoiceControls");
  static uint8_t ram[kPlaitsVoiceRamSize] __attribute__((aligned(8)));
  Parameters p;
  p.time.base = 0.3f;
  p.size.base = 0.4f;
  p.shape.base = 0.2f;
  p.shape.attenuverter = 0.5f;
  p.shape.has_cv = true;
  p.shape.cv = 0.4f;
  p.pitch.base = 7.0f;
  p.pitch.attenuverter = -0.3f;
  p.pitch.has_cv = true;
  p.pitch.cv = 5.0f;
  p.monophonic_mode = false;
  Parameters grains = p;
  FloatFrame in[12];
  grain_voice.Start(ram);
  grain_voice.Render(&grains, false, PITCH_SCALE_OFF, in, 12);
  CHECK(grains.time.base == 0.3f && grains.size.base == 0.4f);
  CHECK(grains.shape.base == kGrainVoiceShape);
  CHECK(grains.shape.value() == kGrainVoiceShape);
  CHECK(grains.pitch.base == 0.0f && !grains.pitch.has_cv);
  CHECK(grains.pitch.attenuverter == -0.3f);
  Parameters delay = p;
  grain_voice.Render(&delay, true, PITCH_SCALE_OFF, in, 12);
  CHECK(delay.shape.base == 0.0f);

  // The block given to the processor is one Plaits voice's: model 9 at C3
  // plus PITCH and its CV, TIMBRE from SHAPE and its CV.
  static uint8_t reference_ram[kPlaitsVoiceRamSize]
      __attribute__((aligned(8)));
  PlaitsVoice reference;
  reference.Init(reference_ram, NULL);
  reference.BypassGate(9);
  grain_voice.Start(ram);
  bool same = true;
  float peak = 0.0f;
  for (int block = 0; block < 400; ++block) {
    Parameters q = p;
    grain_voice.Render(&q, false, PITCH_SCALE_OFF, in, 12);
    PlaitsPatch patch;
    patch.model = 9;
    patch.note = kPlaitsRootNote + 12.0f;
    patch.harmonics = patch.morph = 0.5f;
    patch.timbre = 0.2f + 0.5f * 0.4f;
    float out[12];
    reference.Render(patch, plaits::TRIGGER_UNPATCHED, false, 0.5f, 16, out,
        12);
    for (int i = 0; i < 12; ++i) {
      same = same && in[i].l == out[i] * 0.5f && in[i].r == in[i].l;
      peak = std::max(peak, fabsf(in[i].l));
    }
  }
  CHECK(same);
  CHECK(peak > 0.1f && peak <= 1.0f);

  // No cable: at noon the attenurandomizer leaves TIMBRE at the knob; away
  // from it TIMBRE walks, about 4 s a target CCW and 0.25 s CW.
  for (int amount = -1; amount <= 1; ++amount) {
    Parameters w = p;
    w.shape.has_cv = false;
    w.shape.attenuverter = float(amount);
    grain_voice.Init();
    grain_voice.Start(ram);
    reference.Init(reference_ram, NULL);
    reference.BypassGate(9);
    bool constant = true;
    for (int block = 0; block < 8000; ++block) {  // 2 s.
      Parameters q = w;
      grain_voice.Render(&q, false, PITCH_SCALE_OFF, in, 12);
      PlaitsPatch patch;
      patch.model = 9;
      patch.note = kPlaitsRootNote + 12.0f;
      patch.harmonics = patch.morph = 0.5f;
      patch.timbre = 0.2f;
      float out[12];
      reference.Render(patch, plaits::TRIGGER_UNPATCHED, false, 0.5f, 16,
          out, 12);
      for (int i = 0; i < 12; ++i) {
        constant = constant && in[i].l == out[i] * 0.5f;
      }
    }
    CHECK(constant == !amount);
    CHECK(fabsf(grain_voice.timbre_modulation_.phase_ -
        (amount > 0 ? 0.08f : 0.505f)) < 0.01f);
  }
}

// SEED drives only the grains: the voice, heard fully dry, is the same
// latched with a clock at SEED and unpatched.
void TestGrainVoiceIgnoresSeed() {
  test_checker.Start("TestGrainVoiceIgnoresSeed");
  std::vector<int32_t> runs[2];
  for (int seed = 0; seed < 2; ++seed) {
    Rig r(false, true);
    StartVoice(&r);
    PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 0;
    r.seed_patched = seed != 0;
    ui.seed_button_locked_ = true;
    r.Settle();
    for (int i = 0; i < 2000; ++i) {
      test_seed_input = seed && i % 100 < 20;
      r.Block();
      for (size_t j = 0; j < codec.block_size_; ++j) {
        runs[seed].push_back(r.out[j].l);
      }
    }
  }
  bool loud = false;
  for (size_t i = 0; i < runs[0].size(); ++i) {
    loud = loud || std::abs(runs[0][i] / 2) > 100000000;
  }
  CHECK(loud && runs[0] == runs[1]);
}

// FREEZE: no entry while frozen, an input patched is held until release, and
// FREEZE during the fade drops the start.
void TestGrainVoiceFreeze() {
  test_checker.Start("TestGrainVoiceFreeze");
  Rig r(false, true);
  BootVoice(&r);
  r.Settle();
  PressFreeze(&r);
  CHECK(ui.freeze_button_state());
  TapeMark();
  r.Advance(20000);
  CHECK(!grain_voice_playing && !TapeSilent());
  PressFreeze(&r);
  r.Advance(9900);
  CHECK(!grain_voice_playing);

  // The gate during the fade: the full wait starts again.
  extern float& reverb_style_gain;
  synth_mode_start_time = system_clock.milliseconds();
  for (int i = 0; i < 10000; ++i) SysTick_Handler();
  reverb_style_gain = 1.0f;
  MonitorStateChange();
  CHECK(codec_fade && !grain_voice_playing);
  test_freeze_input = true;
  MonitorStateChange();
  CHECK(!codec_fade && synth_mode_start_time == 0);
  test_freeze_input = false;
  r.Tick(2, true);
  r.Advance(9900);
  CHECK(!grain_voice_playing);
  r.Advance(102);
  CHECK(grain_voice_playing);

  // A gate after the last check, before the tape is cleared.
  r.left = r.right = true;
  r.Settle();
  r.left = r.right = false;
  TapeMark();
  transition.Pause();
  test_freeze_input = true;
  StartSelfPlay(true);
  CHECK(!grain_voice_playing && !TapeSilent());
  CHECK(!transition.blanking());  // Resumed, not restarted.
  test_freeze_input = false;
  r.StartAutomatic();
  CHECK(grain_voice_playing);

  // A gate after the start committed, still on as audio resumes: the voice
  // runs as frozen, heard dry, and the tape does not advance.
  r.left = r.right = true;
  r.Settle();
  r.left = r.right = false;
  transition.Pause();
  StartSelfPlay(true);
  test_freeze_input = true;
  r.Tick(600, false);
  CHECK(grain_voice_playing && Loudness(&r, 100) > 0);
  CHECK(*processor.mutable_delay_write_ptr() == 0);
  test_freeze_input = false;

  // Frozen, an input patched: the voice plays on over the frozen tape.
  r.Settle();
  PressFreeze(&r);
  r.left = true;
  r.Settle();
  CHECK(grain_voice_playing);
  CHECK(processor.media() == Processor::MEDIA_CLEAN_TAPE);
  PressFreeze(&r);
  r.Settle();
  CHECK(!grain_voice_playing);
}

// An input patched while the start fades leaves Granular; patched during the
// codec's blanking it exits after it.
void TestGrainVoiceRepatch() {
  test_checker.Start("TestGrainVoiceRepatch");
  extern float& reverb_style_gain;
  Rig r(false, true);
  BootVoice(&r);
  r.Settle();
  synth_mode_start_time = system_clock.milliseconds();
  for (int i = 0; i < 10000; ++i) SysTick_Handler();
  reverb_style_gain = 1.0f;
  MonitorStateChange();
  CHECK(codec_fade && !grain_voice_playing);
  r.left = true;
  r.Settle();
  CHECK(!grain_voice_playing && !codec_fade);

  r.left = false;
  r.Settle();
  r.Advance(10001);
  CHECK(grain_voice_playing && codec_transition_frames > 0);
  r.left = true;
  r.Settle();
  CHECK(!grain_voice_playing);
  CHECK(processor.media() == Processor::Media(settings.state().media));
}

// The [A] tap is refused; a hold does nothing without a synth start; the
// requested quality and the gain are not written.
void TestGrainVoiceMediaButton() {
  test_checker.Start("TestGrainVoiceMediaButton");
  Rig r(false, true);
  StartVoice(&r);
  r.Settle();
  settings.mutable_state()->gain = 20;
  const uint8_t media = settings.state().media;
  const uint32_t writes = test_writes;
  test_down[SWITCH_MEDIA] = true;
  r.Tick(10, true);
  test_down[SWITCH_MEDIA] = false;
  r.Tick(20, true);
  CHECK(ui.gestures_.cue().pulses == PULSE_DOUBLE);
  CHECK(ui.gestures_.cue().color.r == 255 && !ui.gestures_.cue().color.g);
  r.HoldMedia(true);
  CHECK(settings.state().media == media && settings.state().gain == 20);
  CHECK(test_writes == writes && grain_voice_playing);
  CHECK(processor.media() == Processor::MEDIA_CLEAN_TAPE);
  // Frozen with an input patched the voice plays on; a hold is stock's again.
  PressFreeze(&r);
  r.left = true;
  r.Settle();
  r.HoldMedia(true);
  CHECK(grain_voice_playing && settings.state().gain == 0);
  PressFreeze(&r);
  r.Settle();
  CHECK(!grain_voice_playing && settings.state().media == media);
  CHECK(processor.media() == Processor::Media(media));
  // Control: with the input back, the tap steps the quality.
  test_down[SWITCH_MEDIA] = true;
  r.Tick(10, true);
  test_down[SWITCH_MEDIA] = false;
  r.Settle();
  CHECK(settings.state().media != media);
}

// An input patched and pulled again while the main loop is held (a flash
// erase does that) finds the voice faded out for a stop that no longer
// applies: it fades back in.
void TestGrainVoiceAbandonedExit() {
  test_checker.Start("TestGrainVoiceAbandonedExit");
  for (int i = 0; i < 2; ++i) {
    Rig r(i, true);
    BootVoice(&r);
    if (i) {
      r.Settle();
      r.HoldMedia(true);
      r.Settle();
    } else {
      r.StartAutomatic();
    }
    CHECK(grain_voice_playing);
    r.left = true;
    for (int ms = 0; ms < 1000 && !transition.codec_fade_; ++ms) {
      r.Tick(1, false);
      MainLoopStep();
    }
    CHECK(grain_voice_playing && transition.codec_fade_);
    r.left = false;
    r.Tick(500, false);
    CHECK(transition.faded_out());
    r.Settle();
    CHECK(grain_voice_playing && !transition.codec_fade_);
    CHECK(!transition.faded_out());
  }
}

// Manual start and stop, under FREEZE dropped, by button and gate.
void TestGrainVoiceManualStart() {
  test_checker.Start("TestGrainVoiceManualStart");
  Rig r(true, true);
  BootVoice(&r);
  r.Settle();
  r.Advance(20000);
  CHECK(!grain_voice_playing);
  r.HoldMedia(true);
  CHECK(grain_voice_playing);
  r.Settle();
  r.HoldMedia(true);
  CHECK(!grain_voice_playing && !synth_mode);
  CHECK(processor.media() == Processor::Media(settings.state().media));
  r.Settle();
  for (int gate = 0; gate < 2; ++gate) {
    if (gate) {
      test_freeze_input = true;
    } else {
      PressFreeze(&r);
    }
    r.Tick(10, true);
    r.HoldMedia(true);
    CHECK(!grain_voice_playing && !ui.self_play_requested());
    if (gate) {
      test_freeze_input = false;
    } else {
      PressFreeze(&r);
    }
    r.Settle();
    CHECK(!grain_voice_playing);  // Not run on the thaw.
  }
  r.HoldMedia(true);
  CHECK(grain_voice_playing);
  r.Settle();
  test_freeze_input = true;
  r.Tick(10, true);
  r.HoldMedia(true);
  test_freeze_input = false;
  r.Settle();
  CHECK(grain_voice_playing);
}

// While Beads plays itself the Synth selection picks the player, and a
// processor change ends the voice.
void TestGrainVoiceSynthChange() {
  test_checker.Start("TestGrainVoiceSynthChange");
  for (int manual = 0; manual < 2; ++manual) {
    Rig r(manual != 0, true);
    BootVoice(&r);
    if (manual) {
      r.Settle();
      r.HoldMedia(true);
    } else {
      r.StartAutomatic();
    }
    CHECK(grain_voice_playing);
    // A change into or out of the voice waits for the next entry.
    for (int round = 0; round < 2; ++round) {
      settings.set_synth(round ? SYNTH_PLAITS : SYNTH_BEADS);
      ui.LoadOptions();
      r.Settle();
      r.Settle();
      CHECK(grain_voice_playing == !round && synth_mode == bool(round));
      CHECK(playing_synth == (round ? SYNTH_BEADS : SYNTH_PLAITS));
      // Leave and enter again.
      if (manual) {
        r.HoldMedia(true);
        r.Settle();
        r.HoldMedia(true);
        r.Settle();
      } else {
        r.left = true;
        r.Settle();
        CHECK(!synth_mode && !grain_voice_playing);
        r.left = false;
        r.StartAutomatic();
      }
      CHECK(grain_voice_playing == bool(round) && synth_mode == !round);
      CHECK(playing_synth == (round ? SYNTH_PLAITS : SYNTH_BEADS));
    }
    // Another processor still leaves the voice at once.
    settings.set_spectral(true);
    ui.LoadOptions();
    r.Settle();
    CHECK(!grain_voice_playing && !synth_mode && processor.spectral());
    CHECK(codec.callback_ == &Process);
    settings.set_spectral(false);
    ui.LoadOptions();
    r.Settle();
    CHECK(!processor.spectral());
    CHECK(processor.media() == Processor::Media(settings.state().media));
  }
}

extern void (*test_voice_rendered)();

void ChangeScaleMidBlock() {
  ui.pitch_scale_ = PITCH_SCALE_FIFTHS;
}

// A scale changed by SysTick mid-block reaches the voice and the grains
// together, from the next block.
void TestGrainVoiceScaleOncePerBlock() {
  test_checker.Start("TestGrainVoiceScaleOncePerBlock");
  Rig r(false, true);
  StartVoice(&r);
  r.Settle();
  ui.pitch_scale_ = PITCH_SCALE_OFF;
  r.Block();
  test_voice_rendered = &ChangeScaleMidBlock;
  r.Block();
  test_voice_rendered = NULL;
  CHECK(processor.processor_clean_tape_.granular_player_.pitch_scale_ ==
      PITCH_SCALE_OFF);
  r.Block();
  CHECK(processor.processor_clean_tape_.granular_player_.pitch_scale_ ==
      PITCH_SCALE_FIFTHS);
}

// Attacks finds no hits in the voice and Recent notes keeps none while it
// plays; both work again with an input.
void TestGrainVoiceGrainOptions() {
  test_checker.Start("TestGrainVoiceGrainOptions");
  Rig r(false, true);
  settings.set_attack_mode(ATTACK_MODE_SNAP_AND_TRIGGER);
  settings.set_random_intervals(RANDOM_INTERVALS_RECENT_NOTES);
  StartVoice(&r);
  r.cv_patched[CV_ADC_CHANNEL_PITCH] = true;
  PotsAdc::values_[POTS_ADC_CHANNEL_PITCH_AMOUNT] = 0;
  r.cv[CV_ADC_CHANNEL_PITCH] = 27000;
  r.Settle();
  CHECK(grain_voice_playing && Loudness(&r, 200) > 0);
  const float reference = processor.attack_input_.reference_;
  r.cv[CV_ADC_CHANNEL_PITCH] = 34000;
  r.Settle();
  CHECK(processor.attack_input_.reference_ == reference);
  CHECK(NewestNote(99.0f) == 99.0f);
  r.left = true;
  r.audio = 0x1000000;
  r.Settle();
  CHECK(!grain_voice_playing);
  CHECK(processor.attack_input_.reference_ != reference);
  CHECK(NewestNote(99.0f) != 99.0f);
}

bool MarkedHistory() {
  return processor.processor_clean_tape_.previous_sample_.l != 0.0f ||
      processor.processor_digital_.previous_sample_.l != 0.0f ||
      processor.processor_clean_tape_.multitap_delay_.filter_[0].state_1_ !=
          0.0f ||
      processor.processor_digital_.multitap_delay_.filter_[1].state_2_ != 0.0f ||
      // An overload the voice's own level never reaches.
      processor.processor_clean_tape_.input_limiter_.peak_ > 10.0f ||
      processor.processor_digital_.input_limiter_.peak_lp_ > 10.0f;
}

void MarkHistory() {
  processor.processor_clean_tape_.previous_sample_.l = 0.5f;
  processor.processor_digital_.previous_sample_.l = 0.5f;
  processor.processor_clean_tape_.multitap_delay_.filter_[0].state_1_ = 0.5f;
  processor.processor_digital_.multitap_delay_.filter_[1].state_2_ = 0.5f;
  processor.processor_clean_tape_.input_limiter_.peak_ = 30.0f;
  processor.processor_digital_.input_limiter_.peak_lp_ = 30.0f;
}

// Entering and leaving the voice drops the signal held in the feedback path,
// so the cleared tape starts clean; a quality change keeps it, as stock.
void TestGrainVoiceHistory() {
  test_checker.Start("TestGrainVoiceHistory");
  Rig r(false, true);
  BootVoice(&r);
  r.Settle();
  MarkHistory();
  synth_mode_start_time = system_clock.milliseconds();
  for (int i = 0; i < 10000; ++i) SysTick_Handler();
  for (int i = 0; i < 2000 && !grain_voice_playing; ++i) {
    r.Tick(1, true);
  }
  CHECK(grain_voice_playing && !MarkedHistory());
  r.Settle();
  MarkHistory();
  r.left = true;
  for (int i = 0; i < 2000 && grain_voice_playing; ++i) {
    r.Tick(1, true);
  }
  CHECK(!grain_voice_playing && !MarkedHistory());
  r.Settle();
  MarkHistory();
  processor.processor_vintage_digital_.previous_sample_.l = 0.5f;
  settings.mutable_state()->media = Processor::MEDIA_VINTAGE_DIGITAL;
  for (int i = 0; i < 2000 &&
      processor.media() != Processor::MEDIA_VINTAGE_DIGITAL; ++i) {
    r.Tick(1, true);
  }
  CHECK(processor.media() == Processor::MEDIA_VINTAGE_DIGITAL);
  CHECK(MarkedHistory());
}

// An image without the voice's model plays the six voices and says so.
void TestGrainVoiceMissingModel() {
  test_checker.Start("TestGrainVoiceMissingModel");
  Rig r(false, true);
  BootVoice(&r);
  r.Settle();
  CHECK(!ui.synth_fault_);
  grain_voice_available = false;  // As the region loader finds it.
  r.StartAutomatic();
  CHECK(synth_mode && !grain_voice_playing && ui.synth_fault_);

  // Where the six voices need that model too, another synth plays.
  playable_synths = SynthMask(true, false, true);
  ui.set_playable_synths(playable_synths);
  r.Advance(2);
  CHECK(ui.synth_fault_);
}

// Autosave is off with the voice; a recording saved before is kept, and a
// thaw refused for a low supply is still saved, after which it no longer
// restores.
void TestGrainVoiceBackup() {
  test_checker.Start("TestGrainVoiceBackup");
  Rig r(false, true);
  BootVoice(&r);
  WriteFrozenHeader(1234);
  settings.mutable_state()->frozen = true;
  CHECK(settings.SaveState());
  BootVoice(&r);
  // It loads into Granular, frozen; the voice waits for the release.
  CHECK(ui.freeze_button_state());
  r.Settle();
  r.Advance(20000);
  CHECK(!grain_voice_playing);
  TestFlash().supply_low = true;
  PressFreeze(&r);
  CHECK(!ui.freeze_button_state() && background_buffer_backup.thaw_pending_);
  r.left = r.right = false;
  r.StartAutomatic();
  CHECK(grain_voice_playing && background_buffer_backup.thaw_pending_);
  TestFlash().supply_low = false;
  r.Advance(10001);
  CHECK(!background_buffer_backup.thaw_pending_);
  CHECK(!settings.state().frozen);
  // Frozen with the voice for over 10 s: nothing is written.
  r.Settle();
  PressFreeze(&r);
  const uint32_t writes = test_writes;
  r.Advance(30000);
  CHECK(test_writes == writes && !background_buffer_backup.saving());
  BootVoice(&r);
  CHECK(!ui.freeze_button_state() && !settings.state().frozen);

  // A FREEZE as the voice leaves waits the full delay: its time does not
  // count (#617).
  r.StartAutomatic();
  r.Advance(40000);
  r.left = true;
  for (int ms = 0; ms < 2000 && grain_voice_playing; ++ms) {
    r.Tick(1, false);
    MonitorStateChange();
  }
  CHECK(!grain_voice_playing);
  const uint32_t erases = TestFlashErases();
  test_freeze_input = true;
  r.Block();
  background_buffer_backup.Process(ui.freeze_led_state());
  CHECK(!background_buffer_backup.previous_freeze_state_);
  CHECK(TestFlashErases() == erases);
  test_freeze_input = false;
}

// A profile with Synth Start on [A]+FREEZE keeps a start and stop: when the
// wavetable synth cannot play, the chord starts and stops the voice.
void TestGrainVoiceStartChord() {
  test_checker.Start("TestGrainVoiceStartChord");
  Rig r(true, true);
  uint8_t block[kProfileSize];
  const uint8_t pairs[] = { FEATURE_GRAIN_VOICE, 1 };
  BuildProfile(block, pairs, 1);
  // Synth fixed to the wavetable synth; Synth Start on [A]+FREEZE.
  for (int j = 0; j < block[5]; ++j) {
    uint8_t* e = block + 16 + 6 * j;
    if (e[0] == FEATURE_SYNTH) {
      e[1] = PROFILE_FIXED;
      e[2] = SYNTH_BEADS;
      e[3] = e[4] = e[5] = 0;
    } else if (e[0] == FEATURE_SYNTH_START) {
      e[5] = ACTION_FREEZE;
    } else if (e[5] == ACTION_FREEZE) {
      e[5] = 0;
    }
  }
  const size_t bytes = 6 * block[5];
  const uint32_t crc = Profile::Crc32(block, 16 + bytes);
  for (size_t i = 0; i < 4; ++i) {
    block[16 + bytes + i] = crc >> (8 * i);
  }
  FlashProfile(block);
  r.Reboot(false);
  FlashProfile(factory_profile);
  CHECK(!settings.profile_locked());
  CHECK(settings.profile().Action(ACTION_FREEZE) == FEATURE_SYNTH_START);
  playable_synths = SynthMask(false, true, false);
  ui.set_playable_synths(playable_synths);
  playing_synth = SYNTH_PLAITS;
  r.Settle();
  Chord(&r, SWITCH_FREEZE);
  r.Settle();
  CHECK(grain_voice_playing);
  Chord(&r, SWITCH_FREEZE);
  r.Settle();
  CHECK(!grain_voice_playing);
}

// [A] chords with the voice act as in Granular and step no bank; the release
// after one neither refuses nor steps the quality, and the pots unlock.
void TestGrainVoiceChords() {
  test_checker.Start("TestGrainVoiceChords");
  Rig r(false, true);
  StartVoice(&r);
  r.Settle();
  const uint8_t bank = settings.FeatureValue(FEATURE_PLAITS_BANK);
  const uint8_t media = settings.state().media;
  const uint32_t cue = ui.gestures_.cue_time_;
  Chord(&r, SWITCH_FREEZE);
  Chord(&r, SWITCH_SEED);
  r.Settle();
  CHECK(settings.FeatureValue(FEATURE_PLAITS_BANK) == bank);
  CHECK(settings.state().media == media && grain_voice_playing);
  CHECK(ui.gestures_.cue_time_ == cue ||
      ui.gestures_.cue().pulses != PULSE_DOUBLE);
  for (int i = 0; i < Ui::MIX_PARAMETER_LAST; ++i) {
    CHECK(!ui.assignable_cv_pot_[i].editing_hidden_parameter());
  }
}

// The voice's LED cues: the input meter breathes whatever it records, and
// [A] shows Sunny tape whatever quality is saved.
void TestGrainVoiceCue() {
  test_checker.Start("TestGrainVoiceCue");
  Rig r(false, true);
  StartVoice(&r);
  r.Settle();
  int low = 255;
  int high = 0;
  for (int i = 0; i < 3000; ++i) {
    r.Advance(1);
    const int value = ui.leds_.intensity_[LED_VU_METER];
    low = std::min(low, value);
    high = std::max(high, value);
  }
  CHECK(low < 40 && high > 200);
  // A calibration keeps the meter LED dark, a rejection blinks it.
  const Ui::Mode modes[] = { Ui::MODE_CALIBRATION_1, Ui::MODE_PANIC };
  for (int mode = 0; mode < 2; ++mode) {
    ui.mode_ = modes[mode];
    int drawn = 0;
    for (int i = 0; i < 300; ++i) {
      r.Tick(1, false);
      const int value = ui.leds_.intensity_[LED_VU_METER];
      drawn += value != 0 && (mode == 0 || value != 255);
    }
    CHECK(grain_voice_playing && !drawn);
  }
}

// The refusal flash does not come back when the clock comes round to it.
void TestGrainVoiceCueReplay() {
  test_checker.Start("TestGrainVoiceCueReplay");
  Rig r(false, true);
  StartVoice(&r);
  r.Settle();
  test_down[SWITCH_MEDIA] = true;
  r.Tick(10, true);
  test_down[SWITCH_MEDIA] = false;
  r.Tick(20, true);
  CHECK(ui.gestures_.cue_active());
  ui.gestures_.cue_time_ -= 0x80000000u;  // As 25 days on.
  ui.cue_age_time_ -= 1000;
  ui.DoEvents();
  CHECK(!ui.gestures_.cue_active());
  ui.gestures_.cue_time_ = system_clock.milliseconds();  // A lap on.
  r.Tick(1, false);
  CHECK(ui.leds_.intensity_[LED_MEDIA_R] != 255 ||
        ui.leds_.intensity_[LED_MEDIA_G]);
}

int main() {
  setbuf(stdout, NULL);
  void* flash = mmap(reinterpret_cast<void*>(0x08100000), 0x100000,
      PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
  if (flash == MAP_FAILED) {
    return 2;
  }
  TestSynthWidthCallback();
  TestSynthPitchScaleChain();
  TestCustomScaleCallbackChain();
  TestCloudsSwitch();
  TestAutomaticSelfPlay();
  TestGrainIntervalLimit();
  TestSynthFadeSurvivesTimerReset();
  TestSynthSwapResume();
  TestSynthSwitchBeforeCodecStart();
  TestSynthSwapClearsReverb();
  TestSynthEntryCancelsBackup();
  TestFreezeTimerAfterPause();
  TestRequestedSelfPlay();
  TestManualSelfPlayIdleQuality();
  TestSelfPlayRequestLifecycle();
  TestMonoStereo();
  TestFrozenQualityLock();
  TestOverwriteIndicator();
  TestTriggerOutput();
  TestStartupBranches();
  TestStorageWarning();
  TestSuppressedStorageChord();
  TestWarningChordDebounceBoundary();
  TestWarningQuickRepress();
  TestWarningBounceBetweenReads();
  TestWarningReleaseOnLastPoll();
  TestWarningHighThenLowRead();
  TestWarningRepressOnFirstPoll();
  TestStorageRepair();
  TestFailedBufferLoad();
  TestCallbackCvRouting();
  TestFineTimeCvProfile();
  TestBandwidthProfile();
  TestBandwidthReconfigure();
  TestPitchChain();
  TestQuantizedPitchChain();
  TestPitchScaleForgets();
  TestRandomIntervalsChain();
  TestRecentNotesChain();
  TestSelfPlayFrozenBackup();
  TestThawPendingAcrossEngines();
  TestLowSupplyThawInOtherEngines();
  TestFailedBackupLed();
  TestLegacyPackedStereoBackup();
  TestRestoredBufferEnd();
  TestPlaitsSynthSelection();
  TestRingsSynthOwnership();
  TestFreezeGestureFollowsPlayingSynth();
  TestSpectralEngine();
  TestSpectralEraseStall();
  TestCodecRestartFade();
  TestFreezeAtHandoff();
  TestFreezeAtBoot();
  TestCodecRestartRetry();
  TestCodecKeepsClocks();
  TestSynthLevel();
  TestSynthStopClearsReverb();
  TestPitchNotchLaw();
  TestSeedReplugDiscardsDelayedGate();
  TestSeedLatchPatched();
  TestDelaySeedLatchModes();
  TestOutputGateMinimumLength();
  TestPauseDropsHeldGate();
  TestHeldGateDelaysAutomaticStart();
  TestAttackTriggers();
  TestAttackTriggersPatched();
  TestSnapAfterThaw();
  TestSeedLatchFadeProfile();
  TestManualGainProfile();
  TestOliverbRate();
  TestOliverbEndsClockTracking();
  TestOliverbEndsFreezeFade();
  TestSynthSwapEndsClockTracking();
  TestHeldReverbEndsClockTracking();
  TestOliverbQualityKeepsTail();
  TestGainClippingOffOnInit();
  TestOliverbQualityTapLive();
  TestAttackSensitivityProfile();
  TestSeedStartProfile();
  TestPitchLawProfile();
  TestPlaitsBankProfile();
  TestMixOptionsProfile();
  TestReverbFullWetProfile();
  TestReverbFullWetBloomDecay();
  TestReverbFullWetExclusions();
  TestSendMixProfile();
  TestOutputDivisionProfile();
  TestGrainStealingProfile();
  TestDelayOptionsProfile();
  TestResonatorProfile();
  TestResonatorPage();
  TestSpectralResonatorAssignment();
  TestEffectResonatorAssignment();
  TestResonestorCallback();
  TestResonestorEdges();
  TestResonestorButtonAndJack();
  TestResonestorNotice();
  TestDedicatedSeedLed();
  TestDedicatedReverbPreview();
  TestResonestorRandom();
  TestResonestorHeldPitch();
  TestResonestorReplug();
  TestResonatorDampingCv();
  TestResonatorSeedCallback();
  TestManualDelayRetired();
  TestHoldActionRestartsAutoGain();
  TestUnsupportedTrimPreservesFreeze();
  TestManualSynthStartNeedsGesture();
  TestSlowMediaGestures();
  TestEngineChangeWhileFrozen();
  TestProcessorToggle();
  TestSpectralRoundTrips();
  TestSpectralRefusals();
  TestCalibrationStepOnRelease();
  TestCalibrationExitResumesNormalization();
  TestRejectedCalibrationCue();
  TestFinalCalibrationPersistence();
  TestUnfinishedCalibrationKept();
  TestLockedCalibrationCue();
  TestFactoryCalibrationRepeat();
  TestFactoryCalibrationRestart();
  TestTransitionTraces();
  TestTransitionFadeLevels();
  TestOptionFanOut();
  TestPagePreviewSeedLatchAndTimeScan();
  TestAbyssAssignFallback();
  TestAbyssRoutingSnapshot();
  TestGrainVoiceEntryAndExit();
  TestGrainVoiceControls();
  TestGrainVoiceIgnoresSeed();
  TestGrainVoiceFreeze();
  TestGrainVoiceRepatch();
  TestGrainVoiceAbandonedExit();
  TestGrainVoiceMediaButton();
  TestGrainVoiceManualStart();
  TestGrainVoiceSynthChange();
  TestGrainVoiceScaleOncePerBlock();
  TestGrainVoiceHistory();
  TestGrainVoiceMissingModel();
  TestGrainVoiceGrainOptions();
  TestGrainVoiceBackup();
  TestGrainVoiceStartChord();
  TestGrainVoiceChords();
  TestGrainVoiceCue();
  TestGrainVoiceCueReplay();
  TestAbyssRandomWalk();
  TestAbyssPitchRange();
  TestCueAtTickZero();
  TestFaultCue();
  TestUncalibratedCvs();
  return test_checker.failures() ? 1 : 0;
}
