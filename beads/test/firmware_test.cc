// Copyright 2026 Insolent Construct.
//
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

#include "beads/test/test_fpu.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <new>
#include <string>
#include <vector>
#include <sys/mman.h>

#include "beads/test/test_checker.h"

#define private public
#define protected public
#include "beads/background_buffer_backup.h"
#include "beads/calibrator.h"
#include "beads/cv_reader.h"
#include "beads/dsp/processor.h"
#include "beads/dsp/synth.h"
#include "beads/factory_test.h"
#include "beads/gain_control.h"
#include "beads/ui.h"
#undef protected
#undef private

using namespace beads;
using namespace stmlib;

bool test_down[4];
uint32_t test_writes;
namespace stmlib {
SystemClock system_clock;
}  // namespace stmlib
namespace beads {
// Host linkage needs definitions for these declared constructors.
CvChannel::CvChannel() { }
CvChannel::~CvChannel() { }
PotChannel::PotChannel() { }
PotChannel::~PotChannel() { }
bool test_probe;
bool test_freeze_input;
bool test_seed_input;
uint16_t CvAdc::values_[CV_ADC_CHANNEL_LAST];
uint16_t PotsAdc::values_[POTS_ADC_CHANNEL_LAST];
}  // namespace beads

extern BackgroundBufferBackup background_buffer_backup;
extern Calibrator calibrator;
extern CvReader cv_reader;
extern Codec codec;
extern FactoryTest factory_test;
extern GainControl gain_control;
extern NormalizationDetector normalization_detector;
extern Processor processor;
extern Settings settings;
extern Synth synth;
extern Ui ui;
extern bool synth_mode;
extern int synth_mode_start_time;
extern int codec_transition_frames;
extern volatile bool ready;
extern GateFlags previous_seed;
void Init();
void MonitorStateChange();
void Process(const Codec::Event*, const Codec::Frame*, Codec::Frame*, size_t);
extern "C" void SysTick_Handler();
extern volatile bool codec_fade;
extern volatile float codec_fade_gain;

struct Rig;
Rig* current_rig = NULL;
void RigBlock(Rig* r);

// Only the cache warming/timing call WasteCPUCycles is skipped.
void MainLoopStep() {
  ui.DoEvents();
  factory_test.DoEvents();
  MonitorStateChange();
  if (!synth_mode) {
    background_buffer_backup.Process(ui.freeze_led_state());
  } else if (!ui.freeze_led_state()) {
    background_buffer_backup.RetryThaw();
  }
}

// One main loop pass; the audio interrupt runs on while main waits for a
// fade before a codec restart (#53).
void RunMainLoop() {
  MainLoopStep();
  for (int i = 0; i < 64 && current_rig && codec_fade &&
       codec_fade_gain > 0.0f && codec.callback_; ++i) {
    RigBlock(current_rig);
  }
  if (codec_fade && codec_fade_gain == 0.0f) MainLoopStep();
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

  Rig(bool unpatched = true)
      : left(!unpatched), right(!unpatched), seed_patched(false), audio(0),
        peaks(NULL) {
    current_rig = this;
    TestFlashRepairAll();
    memset(reinterpret_cast<void*>(0x08100000), 255, 0x100000);
    PowerOnObject(&settings);
    settings.Init(false);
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
    Reboot();
  }

  void Reboot(bool seed = false) {
    ready = false;
    PowerOnObject(&background_buffer_backup);
    PowerOnObject(&calibrator);
    PowerOnObject(&cv_reader);
    PowerOnObject(&codec);
    PowerOnObject(&factory_test);
    PowerOnObject(&gain_control);
    PowerOnObject(&normalization_detector);
    PowerOnObject(&processor);
    PowerOnObject(&settings);
    PowerOnObject(&synth);
    PowerOnObject(&ui);
    synth_mode = false;
    synth_mode_start_time = codec_transition_frames = 0;
    previous_seed = GATE_FLAG_LOW;
    std::fill(test_down, test_down + 4, false);
    test_down[SWITCH_SEED] = seed;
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
      codec.callback_(events, in, out, codec.block_size_);
      if (peaks) {
        int32_t peak = 0;
        for (size_t i = 0; i < codec.block_size_; ++i) {
          peak = std::max(peak, std::abs(out[i].l));
        }
        peaks->push_back(peak);
      }
    }
  }

  void Tick(int milliseconds, bool main_loop = true) {
    while (milliseconds--) {
      // The first main step starts the codec; thereafter four callbacks/ms.
      if (main_loop) RunMainLoop();
      for (int i = 0; i < 4; ++i) Block();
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

  void HoldMedia(bool consume = true) {
    test_down[SWITCH_MEDIA] = true;
    Tick(10);
    // The input and pots stay fixed during the hold; only the UI clock matters.
    Advance(1497);
    test_down[SWITCH_MEDIA] = false;
    // Dispatch the hold event, leaving MonitorStateChange to the caller.
    Tick(8, false);
    ui.DoEvents();
    if (consume) RunMainLoop();
  }

  // Eight 32 ms probe windows plus 250 ms of codec blanking.
  void Settle() {
    Tick(600);
    CHECK(codec.idle_stops_ == 0);
  }
};

void RigBlock(Rig* r) { r->Block(); }

std::string Compact(const std::string& source) {
  std::string result;
  for (size_t i = 0; i < source.size(); ++i) {
    if (!isspace(static_cast<unsigned char>(source[i]))) result += source[i];
  }
  return result;
}

// Returns the body of the block that opens at the first `opening` after
// `anchor` in a source file, or an empty string.
std::string Body(const char* path, const char* anchor, const char* opening) {
  std::ifstream file(path);
  std::string source((std::istreambuf_iterator<char>(file)),
      std::istreambuf_iterator<char>());
  size_t start = source.find(anchor);
  if (start == std::string::npos) {
    return std::string();
  }
  start = source.find(opening, start);
  if (start == std::string::npos) {
    return std::string();
  }
  start = source.find('{', start) + 1;
  size_t end = start;
  int depth = 1;
  for (; end < source.size() && depth; ++end) {
    if (source[end] == '{') ++depth;
    if (source[end] == '}') --depth;
  }
  return depth ? std::string() : source.substr(start, end - start - 1);
}

void TestMainLoopMatchesHarness() {
  test_checker.Start("TestMainLoopMatchesHarness");
  // main()'s loop body must equal MainLoopStep() plus the timing call.
  const std::string firmware = Body(
      "beads/beads.cc", "int main(void)", "while (1) {");
  const std::string harness = Body(
      "beads/test/firmware_test.cc", "void MainLoopStep() {", "{");
  CHECK(!firmware.empty() && !harness.empty());
  CHECK(Compact(firmware) ==
      Compact(harness + "processor.WasteCPUCycles(16);"));
}

void TestAutomaticSelfPlay() {
  test_checker.Start("TestAutomaticSelfPlay");
  Rig r;
  r.StartAutomatic();
  CHECK(synth_mode);
  r.left = true;
  r.Settle();
  CHECK(!synth_mode);
  r.left = false;
  r.Settle();
  // Silence now, with no grains or reverb tail from the initial synth.
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 32768;
  // Detection settles within a few hundred milliseconds.
  for (int i = 0; i < 2000 && !normalization_detector.no_input(); ++i) {
    r.Tick(1);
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
  r.Tick(1);
  RunMainLoop();
  CHECK(synth_mode_start_time == 0);
  test_freeze_input = false;
  r.Tick(2);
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

  Rig tail(false);
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 65535;
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 0;
  PotsAdc::values_[POTS_ADC_CHANNEL_SIZE] = 50000;
  PotsAdc::values_[POTS_ADC_CHANNEL_SHAPE] = 0;
  for (int i = 0; i < 3000; ++i) {
    tail.audio = i & 1 ? 0x20000000 : -0x20000000;
    tail.Tick(1);
  }
  tail.left = tail.right = false;
  tail.Tick(100);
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





void TestMonoStereo() {
  test_checker.Start("TestMonoStereo");
  Rig r(false);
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
  Rig r(false);
  r.Settle();
  CHECK(processor.media() == Processor::MEDIA_DIGITAL);
  test_freeze_input = true;
  r.Tick(1);
  test_down[SWITCH_MEDIA] = true;
  r.Tick(10);
  test_down[SWITCH_MEDIA] = false;
  r.Tick(10);
  CHECK(settings.state().media == Processor::MEDIA_VINTAGE_DIGITAL);
  r.right = false;
  r.Settle();
  CHECK(!processor.mono());
  CHECK(processor.media() == Processor::MEDIA_DIGITAL);
  test_freeze_input = false;
  r.Tick(2);
  r.Settle();
  CHECK(processor.mono());
  CHECK(processor.media() == Processor::MEDIA_VINTAGE_DIGITAL);
}

// Check the overwrite reserve supplied to the UI.
void TestOverwriteIndicator() {
  test_checker.Start("TestOverwriteIndicator");
  Rig r(false);
  r.Settle();
  test_freeze_input = true;
  r.Tick(1);
  test_freeze_input = false;
  r.Tick(1);
  // Observe the reserve before each callback (the callback feeds UI first).
  float minimum = 1.0f;
  bool passed = false;
  for (int i = 0; i < 17000; ++i) {
    float expected = processor.overwrite_reserve();
    r.Block();
    CHECK(fabsf(ui.overwrite_reserve_ - expected) < 1.0e-6f);
    minimum = std::min(minimum, ui.overwrite_reserve_);
    if (minimum < 0.01f && ui.overwrite_reserve_ == 1.0f) passed = true;
  }
  CHECK(minimum < 0.01f);
  CHECK(passed);

}

void TestTriggerOutput() {
  test_checker.Start("TestTriggerOutput");
  for (int mode = 0; mode < 2; ++mode) {
    Rig r(!mode);
    PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 0;
    r.audio = 0x10000000;
    r.Settle();
    if (!mode) r.StartAutomatic();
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
  Rig r;
  settings.mutable_persistent_data()->adc_calibration[0].offset = 0.987f;
  settings.SavePersistentData();
  settings.mutable_state()->media = 1;
  settings.mutable_state()->gain = 22;
  settings.SaveState();
  r.Reboot(true);
  CHECK(settings.state().media == 3 && settings.state().gain == 0);
  CHECK(settings.persistent_data().adc_calibration[0].offset == 0.987f);
  CHECK(!factory_test.running());
  // A new module's blank storage starts the factory test.
  memset(reinterpret_cast<void*>(0x08100000), 255, 0x100000);
  r.Reboot();
  CHECK(factory_test.running());
  CHECK(ui.mode_ == Ui::MODE_FACTORY_TEST);
  CHECK(codec.callback_ == &FactoryTest::ProcessFn);
  r.Tick(20);
  uint32_t writes = test_writes;
  r.Reboot();
  CHECK(!factory_test.running());
  CHECK(ui.mode_ == Ui::MODE_NORMAL);
  CHECK(test_writes == writes);
  // Break the persisted CALI header checksum, not the in-memory object:
  // damaged storage never starts the factory test.
  reinterpret_cast<uint8_t*>(0x081e0000)[6] ^= 1;
  reinterpret_cast<uint8_t*>(0x081c0000)[6] ^= 1;  // And its mirror.
  writes = test_writes;
  r.Reboot();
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

// The stage of each masked read, by region: settings, or the frozen buffer.
void RecordStage() {
  const bool settings_read = TestFlash().range_start >= 0x081c0000;
  stages_read |= 1 << (boot_stage + (settings_read ? 0 : 4));
}

// Start-up reads the settings and a frozen buffer in their own stages and
// ends running; a fault shows red and one ASSIGN LED per stage (#112).
// An ADC1 that never calibrated reads nothing: every CV holds 0 V whatever
// the converter's buffer or the saved calibration (#112).
void TestUncalibratedCvs() {
  test_checker.Start("TestUncalibratedCvs");
  Rig r;
  settings.mutable_persistent_data()->adc_calibration[
      CV_ADC_CHANNEL_PITCH].offset = 61.0f;
  settings.SavePersistentData();
  CvAdc::calibrated_ = false;
  r.Reboot();
  for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
    CvAdc::values_[i] = 0;
  }
  for (int i = 0; i < 100; ++i) {
    cv_reader.Read();
  }
  for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
    CHECK(cv_reader.cv(CvAdcChannel(i)) == 0.0f);
  }
  CvAdc::calibrated_ = true;
  r.Reboot();
  for (int i = 0; i < 100; ++i) {
    cv_reader.Read();
  }
  CHECK(cv_reader.cv(CV_ADC_CHANNEL_PITCH) > 1.0f);
}

void TestFaultCue() {
  test_checker.Start("TestFaultCue");
  Rig r;
  settings.mutable_state()->frozen = 1;
  settings.mutable_state()->disable_autosave = 0;
  settings.SaveState();
  boot_stage = 0;
  stages_read = 0;
  TestFlash().on_read = &RecordStage;
  r.Reboot();
  TestFlash().on_read = NULL;
  CHECK(boot_stage == 3);
  CHECK(stages_read == ((1 << 1) | (1 << (2 + 4))));
  LoseCalibration();
  boot_stage = 0;
  r.Reboot();
  CHECK(boot_stage == 3);
  // SEED repair scans the frozen buffer's sectors in their own stage.
  TestFlashDamage(0x08100000 + 32);
  boot_stage = 0;
  stages_read = 0;
  TestFlash().on_read = &RecordStage;
  r.Reboot(true);
  TestFlash().on_read = NULL;
  CHECK(boot_stage == 3);
  CHECK(stages_read & (1 << (2 + 4)));
  CHECK(!(stages_read & (1 << (1 + 4))));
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

void TestStorageWarning() {
  test_checker.Start("TestStorageWarning");
  Rig r;
  settings.mutable_persistent_data()->adc_calibration[0].offset = 0.987f;
  settings.SavePersistentData();
  LoseCalibration();
  static uint8_t sector[0x20000];
  memcpy(sector, reinterpret_cast<void*>(0x081e0000), sizeof(sector));
  const uint32_t writes = test_writes;
  for (int boot = 0; boot < 2; ++boot) {
    r.Reboot();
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
      r.Tick(1);
      lit = lit || AllLeds(255);
      dark = dark || AllLeds(0);
    }
    CHECK(lit && dark);
    CHECK(ui.mode_ == Ui::MODE_STORAGE_WARNING);
    r.Tick(20);
    CHECK(ui.mode_ == Ui::MODE_NORMAL);
    r.Tick(2000);
    test_down[SWITCH_ASSIGN] = false;
    test_down[SWITCH_MEDIA] = false;
    r.Tick(100);
    CHECK(ui.mode_ == Ui::MODE_NORMAL);
    CHECK(settings.state().assignable_cv_destination == 0);
    CHECK(settings.state().media == 3);
    // Then normal play; changes apply in RAM and nothing is written.
    test_down[SWITCH_MEDIA] = true;
    r.Tick(50);
    test_down[SWITCH_MEDIA] = false;
    r.Tick(50);
    CHECK(settings.state().media == 2);
    CHECK(test_writes == writes);
    TestFlashExpose(true);
    CHECK(!memcmp(sector, reinterpret_cast<void*>(0x081e0000),
        sizeof(sector)));
  }
}

void TestSuppressedStorageChord() {
  test_checker.Start("TestSuppressedStorageChord");
  Rig r(false);
  LoseCalibration();
  r.Reboot();
  test_down[SWITCH_ASSIGN] = true;
  r.Tick(3010);
  CHECK(ui.mode_ == Ui::MODE_NORMAL);
  test_down[SWITCH_FREEZE] = true;
  r.Tick(10);
  CHECK(ui.freeze_button_state_);
  CHECK(!settings.state().disable_autosave);
}

void TestSuppressedMediaPotGesture() {
  test_checker.Start("TestSuppressedMediaPotGesture");
  Rig r(false);
  LoseCalibration();
  r.Reboot();
  test_down[SWITCH_MEDIA] = true;
  r.Tick(3010);
  CHECK(ui.mode_ == Ui::MODE_NORMAL);
  const State before = settings.state();
  test_down[SWITCH_ASSIGN] = true;
  r.Tick(20);
  PotsAdc::values_[POTS_ADC_CHANNEL_FEEDBACK] = 32768;
  r.Tick(50);
  CHECK(settings.state().gain == before.gain);
  CHECK(settings.state().assignable_cv_destination == 3);
  CHECK(settings.state().assignable_cv_amount[Ui::MIX_PARAMETER_FEEDBACK] !=
      before.assignable_cv_amount[Ui::MIX_PARAMETER_FEEDBACK]);
}

void TestWarningChordDebounceBoundary() {
  test_checker.Start("TestWarningChordDebounceBoundary");
  Rig r(false);
  LoseCalibration();
  r.Reboot();
  while (system_clock.milliseconds() - ui.storage_status_time_ < 2998) {
    r.Advance(1);
  }
  CHECK(ui.mode_ == Ui::MODE_STORAGE_WARNING);
  test_down[SWITCH_ASSIGN] = true;
  r.Tick(20);
  CHECK(ui.mode_ == Ui::MODE_NORMAL);
  test_down[SWITCH_FREEZE] = true;
  r.Tick(20);
  CHECK(ui.freeze_button_state_);
  CHECK(!settings.state().disable_autosave);
}

void TestStorageRepair() {
  test_checker.Start("TestStorageRepair");
  // A torn calibration with its mirror intact: restored without a word,
  // and no repair touches the frozen buffer.
  {
    Rig r;
    settings.mutable_persistent_data()->adc_calibration[0].offset = 0.987f;
    settings.SavePersistentData();
    TestFlashDamage(0x081e0000 + 32);
    TestFlashDamage(0x08100000 + 0x30000);
    r.Reboot();
    CHECK(!settings.write_locked());
    CHECK(ui.mode_ == Ui::MODE_NORMAL);
    CHECK(settings.persistent_data().adc_calibration[0].offset == 0.987f);
    CHECK(TestFlash().num_damaged == 1);
  }
  // Repaired with the factory calibration: the green mode LED blinks for
  // 3 s with the three ASSIGN LEDs lit, and the frozen buffer is erased.
  {
    Rig r;
    LoseCalibration();
    TestFlashDamage(0x08100000 + 0x30000);
    r.Reboot(true);
    CHECK(settings.repair() == STORAGE_REPAIR_CALIBRATION_RESET);
    CHECK(!settings.write_locked());
    CHECK(TestFlash().num_damaged == 0);
    CHECK(ui.mode_ == Ui::MODE_REPAIR_CALIBRATION_RESET);
    r.Tick(100);
    CHECK(ui.leds_.intensity_[LED_MEDIA_G] == 255);
    CHECK(ui.leds_.intensity_[LED_MEDIA_R] == 0);
    CHECK(ui.leds_.intensity_[LED_ASSIGN_1] == 255);
    CHECK(ui.leds_.intensity_[LED_ASSIGN_2] == 255);
    CHECK(ui.leds_.intensity_[LED_ASSIGN_3] == 255);
    r.Tick(500);
    CHECK(ui.leds_.intensity_[LED_MEDIA_G] == 0);
    r.Tick(2420);
    CHECK(ui.mode_ == Ui::MODE_NORMAL);
    test_down[SWITCH_SEED] = false;
    r.Reboot();
    CHECK(ui.mode_ == Ui::MODE_NORMAL);
    CHECK(!settings.write_locked());
  }
  // Failed: red mode LED and ASSIGN LEDs blinking; still guarded, and the
  // frozen buffer is left alone.
  {
    Rig r;
    LoseCalibration();
    TestFlashDamage(0x08100000 + 0x30000);
    TestFlashFailures() = 1000;
    r.Reboot(true);
    TestFlashFailures() = 0;
    CHECK(settings.repair() == STORAGE_REPAIR_FAILED);
    CHECK(settings.write_locked());
    CHECK(TestFlash().num_damaged == 3);
    CHECK(ui.mode_ == Ui::MODE_REPAIR_FAILED);
    r.Tick(50);
    CHECK(ui.leds_.intensity_[LED_MEDIA_R] == 255);
    CHECK(ui.leds_.intensity_[LED_MEDIA_G] == 0);
    CHECK(ui.leds_.intensity_[LED_ASSIGN_2] == 255);
    r.Tick(100);
    CHECK(ui.leds_.intensity_[LED_MEDIA_R] == 0);
    CHECK(ui.leds_.intensity_[LED_ASSIGN_2] == 0);
    r.Tick(2900);
    CHECK(ui.mode_ == Ui::MODE_NORMAL);
    test_down[SWITCH_SEED] = false;
    r.Reboot();
    CHECK(ui.mode_ == Ui::MODE_STORAGE_WARNING);
    // The lock holds for the frozen buffer's erase too.
    background_buffer_backup.EraseDamagedSectors();
    CHECK(TestFlash().num_damaged == 3);
    TestFlashRepairAll();
  }
}

// Hermite reads crossing the end of the buffer, with its last item.
template<typename Line>
void ReadBufferEnd(const Line& line, FloatFrame* frames, int count) {
  const int n = Line::MAX_DELAY;
  const int write_ptr = line.write_ptr_;
  for (int k = 0; k < count; ++k) {
    const int delay = ((1 - (k + 1) - write_ptr) % n + n) % n;
    frames[k] = line.template Read<INTERPOLATION_HERMITE>(delay, 0.25f);
  }
}

template<typename Line>
void CheckRestoredBufferEnd(Line* line, bool mono) {
  typedef BackgroundBufferBackup::BufferBackupHeader Header;
  Header* header = reinterpret_cast<Header*>(0x08100000);
  Rig r(false);
  // A stock backup (no CRC) puts the processor in Vintage digital.
  memset(header, 0, sizeof(*header));
  header->tag = 0x5a5a5246;
  header->media = Processor::MEDIA_VINTAGE_DIGITAL;
  header->mono = mono;
  settings.mutable_state()->frozen = true;
  CHECK(settings.SaveState());
  r.Reboot();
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
  r.Reboot();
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
  Rig r(false);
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
  r.Reboot();
  CHECK(!ui.freeze_button_state());
  r.Settle();
  CHECK(!synth_mode);
  CHECK(processor.media() == Processor::MEDIA_CLEAN_TAPE);
  CHECK(!processor.mono());
  CHECK(settings.state().media == Processor::MEDIA_CLEAN_TAPE);
  TestFlashRepairAll();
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
  for (int channel = 0; channel < CV_ADC_CHANNEL_LAST; ++channel) {
    Rig r(false);
    for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) r.cv_patched[i] = true;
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
    r.cv[channel] = 30000;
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
      ModulatedParameter d;
      d.base = cv_reader.pot(POTS_ADC_CHANNEL_DENSITY);
      d.cv = cv_reader.cv(CV_ADC_CHANNEL_DENSITY);
      Processor::MixParameters m;
      float mix[3];
      for (int i = 0; i < 3; ++i) {
        mix[i] = ui.mix_parameter(Ui::MixParameter(i)) * 1.005f;
        if (i == 0) mix[i] += cv_reader.cv(CV_ADC_CHANNEL_ASSIGN) - 0.002f;
        CONSTRAIN(mix[i], 0.0f, 1.0f);
      }
      m.feedback = mix[0];
      m.dry_wet = mix[1];
      m.reverb_amount = mix[2];
      m.output_gate = false;
      FloatFrame in[kMaxCodecBlockSize];
      FloatFrame out[kMaxCodecBlockSize];
      bool freeze[kMaxCodecBlockSize] = { };
      for (size_t i = 0; i < codec.block_size_; ++i) in[i] = 0.0f;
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
    Rig r(mode != 0);
    r.cv_patched[CV_ADC_CHANNEL_PITCH] = true;
    r.cv_patched[CV_ADC_CHANNEL_DENSITY] = true;
    PotsAdc::values_[POTS_ADC_CHANNEL_PITCH_AMOUNT] = 65535;
    PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 0;
    r.Settle();
    if (mode) r.StartAutomatic();
    const float base = mode ? synth.wavetable_voice_.frequency_ :
        NextGrainSpeed(&r);
    r.cv[CV_ADC_CHANNEL_PITCH] = 26214;  // 1 V: 1/10 ADC range.
    r.Tick(30);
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
    if (delta < 0.0f) delta += 1.0f;
    r.cv[CV_ADC_CHANNEL_DENSITY] = 26214;  // 1 V -> 0.2 -> 12 st.
    r.Block();
    const float after = trigger.phase_;
    r.Block();
    float shifted = trigger.phase_ - after;
    if (shifted < 0.0f) shifted += 1.0f;
    // Phase subtraction introduces rounding; this is <0.01 semitone.
    CHECK(fabsf(12.0f * log2f(shifted / delta) - 12.0f) < 0.01f);
  }
}



// A change at the same sample rate keeps the converter clocked (#53):
// rate changes use the reset-held restart sequence.
void TestCodecKeepsClocks() {
  test_checker.Start("TestCodecKeepsClocks");
  Rig r(false);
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
      r.Tick(1);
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

void TestCodecRestartRetry() {
  test_checker.Start("TestCodecRestartRetry");
  Rig r(false);
  r.Settle();
  const int restarts = codec.restarts_;
  codec.fail_restart_ = true;
  settings.mutable_state()->media = Processor::MEDIA_VINTAGE_DIGITAL;
  for (int i = 0; i < 200 && codec.running_; ++i) {
    r.Tick(1);
  }
  CHECK(!codec.running_);
  CHECK(codec.callback_ == NULL);
  codec.fail_restart_ = false;
  r.Tick(50);
  CHECK(!codec.running_);
  r.Tick(300);
  CHECK(codec.running_);
  CHECK(codec.restarts_ == restarts + 1);
  CHECK(codec.previous_sample_rate_ == 0);
  CHECK(codec.sample_rate_ == int(processor.sample_rate()));
  CHECK(codec.callback_ == &Process);
  CHECK(codec_transition_frames == 0);
}

void TestSynthFadeSurvivesTimerReset() {
  test_checker.Start("TestSynthFadeSurvivesTimerReset");
  Rig r(false);
  r.Settle();
  r.left = r.right = false;
  r.Settle();
  CHECK(normalization_detector.no_input());
  codec_fade_gain = 1.0f;
  synth_mode_start_time = system_clock.milliseconds();
  for (int i = 0; i < 10000; ++i) SysTick_Handler();
  MainLoopStep();
  CHECK(codec_fade && !synth_mode);
  synth_mode_start_time = 0;  // A late output peak in the callback.
  r.Tick(20);
  CHECK(synth_mode);
}

void TestSynthEntryCancelsBackup() {
  test_checker.Start("TestSynthEntryCancelsBackup");
  Rig r(false);
  r.Settle();
  r.left = r.right = false;
  r.Settle();
  CHECK(normalization_detector.no_input() && !synth_mode);
  synth_mode_start_time = system_clock.milliseconds();
  for (int i = 0; i < 10000; ++i) SysTick_Handler();
  codec_fade_gain = 0.0f;
  // The callback reported thaw before the backup's next main loop pass.
  background_buffer_backup.previous_freeze_state_ = true;
  background_buffer_backup.remaining_sectors_ = 1;
  MonitorStateChange();
  CHECK(synth_mode);
  CHECK(!background_buffer_backup.busy());
}

void TestSynthEntryCancelsBackupRetry() {
  test_checker.Start("TestSynthEntryCancelsBackupRetry");
  Rig r(false);
  r.Settle();
  r.left = r.right = false;
  r.Settle();
  CHECK(normalization_detector.no_input() && !synth_mode);
  synth_mode_start_time = system_clock.milliseconds();
  for (int i = 0; i < 10000; ++i) SysTick_Handler();
  codec_fade_gain = 0.0f;
  background_buffer_backup.previous_freeze_state_ = true;
  background_buffer_backup.retry_pending_ = true;
  MonitorStateChange();
  CHECK(synth_mode);
  CHECK(!background_buffer_backup.saving());
}

void CheckBackupRetryLedDuringWrite() {
  SysTick_Handler();
  CHECK(ui.leds_.intensity_[LED_FREEZE] == 128);
}

void TestBackupRetryLed() {
  test_checker.Start("TestBackupRetryLed");
  Rig r(false);
  ui.set_freeze_led_state(true);
  background_buffer_backup.retry_pending_ = true;
  SysTick_Handler();
  CHECK(ui.leds_.intensity_[LED_FREEZE] == 128);
  settings.mutable_state()->disable_autosave = true;
  SysTick_Handler();
  CHECK(ui.leds_.intensity_[LED_FREEZE] == 255);
  settings.mutable_state()->disable_autosave = false;
  background_buffer_backup.previous_freeze_state_ = true;
  background_buffer_backup.commit_pending_ = true;
  background_buffer_backup.retry_start_time_ =
      system_clock.milliseconds() - 10000;
  const uint32_t writes = test_writes;
  TestFlash().on_write = &CheckBackupRetryLedDuringWrite;
  background_buffer_backup.Process(true);
  TestFlash().on_write = NULL;
  CHECK(test_writes > writes && settings.state().frozen);
  SysTick_Handler();
  CHECK(ui.leds_.intensity_[LED_FREEZE] == 255);
}

// Codec restarts fade out first (#53): the output steps down to silence
// over about 10 ms instead of stopping at full level.
void TestCodecRestartFade() {
  test_checker.Start("TestCodecRestartFade");
  Rig r(false);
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
  while (last && peaks[last - 1] == 0) --last;
  CHECK(last > 40);
  printf("Restart fade: steady %d, last %d\n", steady, peaks[last - 1]);
  CHECK(peaks[last - 1] < steady / 8);

  // FREEZE during the fade postpones the restart without leaving silence.
  r.Settle();
  settings.mutable_state()->media = (settings.state().media + 1) % 4;
  MainLoopStep();
  CHECK(codec_fade);
  test_freeze_input = true;
  for (int i = 0; i < 400; ++i) {
    r.Block();
    MainLoopStep();
  }
  CHECK(!codec_fade && codec_fade_gain == 1.0f);
  test_freeze_input = false;
  r.Settle();
}

// Stock reverb memory keeps decaying after the synth stops. Same-rate mode
// changes still fade and keep the converter running.
void TestSynthStopPreservesReverb() {
  test_checker.Start("TestSynthStopPreservesReverb");
  extern uint16_t reverb_buffer[];
  Rig r;
  PotsAdc::values_[POTS_ADC_CHANNEL_REVERB] = 60000;
  r.StartAutomatic();
  CHECK(synth_mode);
  r.Tick(500);
  bool used = false;
  for (int i = 0; i < 32768 && !used; ++i) {
    used = reverb_buffer[i] != 0;
  }
  CHECK(used);
  const int starts = codec.starts_;
  const int stops = codec.stops_;
  r.left = true;
  for (int i = 0; i < 2000 && synth_mode; ++i) {
    r.Tick(1);
  }
  CHECK(!synth_mode && codec_transition_frames > 0);
  CHECK(codec.callback_ == &Process);
  CHECK(codec.starts_ == starts && codec.stops_ == stops);
  used = false;
  for (int i = 0; i < 32768 && !used; ++i) {
    used = reverb_buffer[i] != 0;
  }
  CHECK(used);
  std::vector<int32_t> peaks;
  r.peaks = &peaks;
  r.Settle();
  r.peaks = NULL;
  CHECK(!codec_fade && codec_fade_gain == 1.0f);
  CHECK(codec_transition_frames == 0 && codec.callback_ == &Process);
  CHECK(!peaks.empty());
  const int32_t tail_peak = peaks.empty() ? 0
      : *std::max_element(peaks.begin(), peaks.end());
  printf("Synth stop: tail peak %d, converter restarts %d\n",
      tail_peak, codec.starts_ - starts);
  CHECK(tail_peak > 0x10000);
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
// in use, in flash and in the mirror, and all LEDs blink as for a rejected
// step. One in range is saved.
// No flash read, the main loop's longest wait, sees a refused calibration
// in use (#481).
const PersistentData* refused_check = NULL;
int refused_in_use = 0;

void CheckRefusedNotInUse() {
  if (refused_check &&
      !SameCalibration(settings.persistent_data(), *refused_check)) {
    ++refused_in_use;
  }
}

void TestRejectedCalibrationCue() {
  test_checker.Start("TestRejectedCalibrationCue");
  for (int failure = 0; failure < 3; ++failure) {
    const bool wild = failure == 1;
    const bool low_supply = failure == 2;
    const bool rejected = wild || low_supply;
    Rig r(false);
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
    static uint8_t mirror[0x20000];
    TestFlashExpose(true);
    memcpy(mirror, reinterpret_cast<const void*>(0x081c0000), sizeof(mirror));
    TestFlashExpose(false);
    // The last event over a second ago, as after a slow flash rewrite.
    for (int i = 0; i < 400 && ui.queue_.idle_time() <= 1500; ++i) {
      r.Advance(10);
    }
    CHECK(ui.queue_.idle_time() > 1500);
    ui.mode_ = Ui::MODE_CALIBRATION_4;
    TestFlash().supply_low = low_supply;
    refused_check = wild ? &stored : NULL;
    refused_in_use = 0;
    TestFlash().on_read = &CheckRefusedNotInUse;
    ui.NextCalibrationStep();
    TestFlash().on_read = NULL;
    refused_check = NULL;
    CHECK(refused_in_use == 0);
    TestFlash().supply_low = false;
    CHECK(ui.mode_ == (rejected ? Ui::MODE_PANIC : Ui::MODE_NORMAL));
    CHECK(SameCalibration(settings.persistent_data(), rejected ? stored : attempt));
    TestFlashExpose(true);
    // The mirror's calibration; its State slots take a copy at each rewrite.
    const bool same_mirror = !memcmp(
        mirror, reinterpret_cast<const void*>(0x081c0000),
        (8 + sizeof(PersistentData) + 31) & ~31u);
    TestFlashExpose(false);
    CHECK(same_mirror == rejected);
    if (rejected) {
      r.Advance(500);
      CHECK(ui.mode_ == Ui::MODE_PANIC);
      r.Advance(1000);
      CHECK(ui.mode_ == Ui::MODE_NORMAL);
    }
    Settings loaded;
    CHECK(loaded.Init(false));
    CHECK(SameCalibration(loaded.persistent_data(), rejected ? stored : attempt));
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

// The next save rewrites the settings sector, as when it is full.
void RewriteOnNextSave() {
  settings.chunk_storage_.next_state_chunk_index_ = 0xffff;
  settings.SaveState();
}

// #346: a run that doesn't complete changes nothing, in use or in flash,
// though the sector is rewritten during it: a step rejected after the
// offsets, or after the pitch, or the run left by the autosave chord.
void TestCalibrationExitResumesNormalization() {
  test_checker.Start("TestCalibrationExitResumesNormalization");
  Rig r(false);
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
    Rig r(false);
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

// FREEZE after the fade but before the next block still holds the handoff
// (#432).
void TestFreezeAtHandoff() {
  test_checker.Start("TestFreezeAtHandoff");
  Rig r(false);
  for (int gate = 0; gate < 2; ++gate) {
    r.Settle();
    const Processor::Media before = processor.media();
    settings.mutable_state()->media = (before + 1) % 4;
    MainLoopStep();
    CHECK(codec_fade);
    for (int i = 0; i < 200 && codec_fade_gain > 0.0f; ++i) {
      r.Block();
    }
    CHECK(codec_fade_gain == 0.0f && !ui.freeze_led_state());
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
    CHECK(processor.media() == before && codec_fade_gain == 1.0f);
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

// A FREEZE pulse that only the main loop saw, before any block did, leaves
// the synth's start timer alone (#432).
void TestLiveFreezeKeepsSynthTimer() {
  test_checker.Start("TestLiveFreezeKeepsSynthTimer");
  Rig r(false);
  r.Settle();
  r.left = r.right = false;
  r.Settle();
  CHECK(normalization_detector.no_input() && !synth_mode);
  CHECK(synth_mode_start_time != 0);
  while (system_clock.milliseconds() - synth_mode_start_time < 9900) {
    r.Advance(1);
  }
  test_freeze_input = true;
  MainLoopStep();
  test_freeze_input = false;
  r.Advance(300);
  CHECK(synth_mode);
  r.Settle();
}

// FREEZE gated or held from power-up, with no frozen recording, still starts
// the audio (#467).
void TestFreezeAtBoot() {
  test_checker.Start("TestFreezeAtBoot");
  Rig r(false);
  for (int button = 0; button < 2; ++button) {
    r.Reboot();
    // Init never reads the gate pin; it is high from the first main pass.
    test_freeze_input = !button;
    test_down[SWITCH_FREEZE] = button;
    CHECK(!codec.running_);
    std::vector<int32_t> peaks;
    r.peaks = &peaks;
    for (int ms = 0; ms < 600; ++ms) {
      r.audio = ms & 1 ? 0x20000000 : -0x20000000;
      r.Tick(1, true);
    }
    r.peaks = NULL;
    CHECK(codec.running_ && codec.callback_ == &Process);
    CHECK(peaks.size() > 2000 && peaks.back() > 0x08000000);
    CHECK(ui.freeze_led_state());
    test_freeze_input = false;
    test_down[SWITCH_FREEZE] = false;
    r.Settle();
  }
}

// A thaw refused for a low supply is saved in synth mode too, once the
// supply recovers (#483).
void TestLowSupplyThawInSynthMode() {
  test_checker.Start("TestLowSupplyThawInSynthMode");
  Rig r(false);
  r.Settle();
  settings.mutable_state()->frozen = 1;
  settings.SaveState();
  background_buffer_backup.previous_freeze_state_ = true;
  TestFlash().supply_low = true;
  MainLoopStep();
  CHECK(background_buffer_backup.thaw_pending_);
  r.left = r.right = false;
  r.StartAutomatic();
  CHECK(synth_mode && background_buffer_backup.thaw_pending_);
  TestFlash().supply_low = false;
  // Not while FREEZE holds the synth.
  ui.freeze_button_state_ = true;
  r.Tick(1, false);  // The blocks see it first.
  r.Tick(100);
  CHECK(ui.freeze_led_state() && background_buffer_backup.thaw_pending_);
  CHECK(background_buffer_backup.thaw_retries_ == 0);
  ui.freeze_button_state_ = false;
  r.Tick(10);
  CHECK(!background_buffer_backup.thaw_pending_);
  Settings loaded;
  CHECK(loaded.Init(false) && !loaded.state().frozen);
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
// the main loop saves (#464).
void TestFactoryCalibrationRepeat() {
  test_checker.Start("TestFactoryCalibrationRepeat");
  Rig r(false);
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
  const uint32_t repeated = test_writes + TestFlashErases();
  MainLoopStep();
  CHECK(test_writes + TestFlashErases() > repeated);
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
// what it accepted; a queued or panel restart meanwhile changes nothing. A
// refused save replies 0 (#464).
void TestFactoryCalibrationRestart() {
  test_checker.Start("TestFactoryCalibrationRestart");
  Rig r(false);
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
  memset(&port, 0, sizeof(port));
}

// A gate delayed before SEED was unpatched starts no grain on a replug (#475).
void TestSeedReplugDiscardsDelayedGate() {
  test_checker.Start("TestSeedReplugDiscardsDelayedGate");
  Rig r(false);
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 32768;
  r.Settle();
  // Control the detector's decision independently of the audio callback.
  normalization_detector.prescaler_count_ = 0x7fffffff;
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
  normalization_detector.prescaler_count_ = 0x7fffffff;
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

// Hours without a grain: each audio block keeps every grain interval in range.
void TestGrainIntervalLimit() {
  test_checker.Start("TestGrainIntervalLimit");
  Rig r(false);
  r.Settle();
  CHECK(!synth_mode);
  // DENSITY at noon starts no grain.
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 32768;
  r.Tick(100);
  DelayGranularPlayer* players[] = {
    &processor.processor_digital_.granular_player_,
    &processor.processor_vintage_digital_.granular_player_,
    &processor.processor_clean_tape_.granular_player_,
    &processor.processor_dirty_tape_.granular_player_
  };
  for (int i = 0; i < 4; ++i) {
    players[i]->grain_interval_ = INT_MAX - 64;
  }
  r.Tick(10);
  int longest = 0;
  for (int i = 0; i < 4; ++i) {
    CHECK(players[i]->grain_interval_ <= kMaxGrainInterval +
        int(kMaxCodecBlockSize));
    longest = std::max(longest, players[i]->grain_interval_);
  }
  CHECK(longest > kMaxGrainInterval);

  Rig s;
  s.StartAutomatic();
  CHECK(synth_mode);
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 32768;
  s.Tick(100);
  WavetableGranularPlayer* player = &synth.wavetable_granular_player_;
  player->grain_interval_ = INT_MAX - 64;
  s.Tick(10);
  CHECK(player->grain_interval_ > kMaxGrainInterval);
  CHECK(player->grain_interval_ <= kMaxGrainInterval +
      int(kMaxCodecBlockSize));
}

// A knob stays with the button that holds it while [A] and [M] overlap (#605).
void TestKnobOwner() {
  test_checker.Start("TestKnobOwner");
  uint16_t* knob = &PotsAdc::values_[POTS_ADC_CHANNEL_FEEDBACK];
  const State& state = settings.state();
  // [M] goes down as [A] is let go, with and without a gain edit, and with
  // FREEZE pressed during the [A] hold or not.
  for (int freeze = 0; freeze < 2; ++freeze) {
    for (int edit = 0; edit < 2; ++edit) {
      Rig r;
      r.Tick(600);
      const uint8_t media = state.media;
      test_down[SWITCH_MEDIA] = true;
      r.Tick(20);
      if (freeze) {
        test_down[SWITCH_FREEZE] = true;
        r.Tick(20);
        test_down[SWITCH_FREEZE] = false;
        r.Tick(20);
      }
      if (edit) {
        *knob = 40000;
        r.Tick(50);
        CHECK(state.gain != 0);
      }
      const uint8_t gain = state.gain;
      const uint8_t destination = state.assignable_cv_destination;
      const uint8_t amount = state.assignable_cv_amount[0];
      test_down[SWITCH_ASSIGN] = true;
      r.Tick(4);
      test_down[SWITCH_MEDIA] = false;
      r.Tick(30);
      CHECK(state.assignable_cv_destination == destination);
      CHECK(state.assignable_cv_amount[0] == amount);
      CHECK(state.media == (edit ? media : (media + 3) % 4));
      // [M] is still down: the FEEDBACK knob writes nothing.
      const float feedback = ui.mix_parameter(Ui::MIX_PARAMETER_FEEDBACK);
      *knob = 20000;
      r.Tick(50);
      CHECK(state.assignable_cv_destination == destination);
      CHECK(state.assignable_cv_amount[0] == amount);
      CHECK(ui.mix_parameter(Ui::MIX_PARAMETER_FEEDBACK) == feedback);
      CHECK(state.gain == gain);
      // Once both are up, a fresh press of [M] edits as usual.
      test_down[SWITCH_ASSIGN] = false;
      r.Tick(30);
      test_down[SWITCH_ASSIGN] = true;
      r.Tick(20);
      *knob = 40000;
      r.Tick(50);
      CHECK(state.assignable_cv_destination == 3);
      CHECK(state.assignable_cv_amount[0] != amount);
      CHECK(state.gain == gain);
    }
  }
  // [A] is let go and [M] pressed on the same tick, after a gain edit or not.
  // [A]'s release is handled first, so [M]'s press finds the knob free: a new
  // hold, which writes nothing until the knob moves 3% from there.
  for (int edit = 0; edit < 2; ++edit) {
    Rig r;
    r.Tick(600);
    test_down[SWITCH_MEDIA] = true;
    r.Tick(20);
    if (edit) {
      *knob = 40000;
      r.Tick(50);
    }
    const uint8_t gain = state.gain;
    const uint8_t destination = state.assignable_cv_destination;
    const uint8_t amount = state.assignable_cv_amount[0];
    const uint16_t position = *knob;
    test_down[SWITCH_MEDIA] = false;
    test_down[SWITCH_ASSIGN] = true;
    r.Tick(30);
    *knob = position + 1300;  // 2% of the travel.
    r.Tick(50);
    CHECK(state.assignable_cv_destination == destination);
    CHECK(state.assignable_cv_amount[0] == amount);
    *knob = position + 20000;
    r.Tick(50);
    CHECK(state.assignable_cv_destination == 3);
    CHECK(state.assignable_cv_amount[0] != amount);
    CHECK(state.gain == gain);
  }
  // [A] goes down as [M] is let go, the press reported as the release is or
  // before it.
  for (int lead = 0; lead <= 4; lead += 4) {
    Rig r;
    r.Tick(600);
    test_down[SWITCH_ASSIGN] = true;
    r.Tick(20);
    test_down[SWITCH_MEDIA] = true;
    r.Tick(lead);
    test_down[SWITCH_ASSIGN] = false;
    r.Tick(30);
    const uint8_t amount = state.assignable_cv_amount[0];
    const float feedback = ui.mix_parameter(Ui::MIX_PARAMETER_FEEDBACK);
    *knob = 40000;
    r.Tick(50);
    CHECK(state.gain == 0);
    CHECK(state.assignable_cv_amount[0] == amount);
    CHECK(ui.mix_parameter(Ui::MIX_PARAMETER_FEEDBACK) == feedback);
    test_down[SWITCH_MEDIA] = false;
    r.Tick(30);
    test_down[SWITCH_MEDIA] = true;
    r.Tick(20);
    *knob = 20000;
    r.Tick(50);
    CHECK(state.gain != 0);
    CHECK(state.assignable_cv_amount[0] == amount);
  }
  {
    // [A] to [M] and straight back: [A] is down again before [M]'s release, so
    // its press takes the knob as a new hold, with the 3% measured from there.
    Rig r;
    r.Tick(600);
    test_down[SWITCH_MEDIA] = true;
    r.Tick(20);
    test_down[SWITCH_ASSIGN] = true;
    r.Tick(4);
    test_down[SWITCH_MEDIA] = false;
    r.Tick(30);
    *knob = 1300;  // 2% of the travel.
    r.Tick(50);
    test_down[SWITCH_MEDIA] = true;
    r.Tick(4);
    test_down[SWITCH_ASSIGN] = false;
    r.Tick(30);
    *knob = 2600;
    r.Tick(50);
    CHECK(state.gain == 0);
    *knob = 40000;
    r.Tick(50);
    CHECK(state.gain != 0);
  }
  {
    // [A] is tapped as [M] is let go: already on its way up at [M]'s release.
    // The tap steps the quality, and the knob is free afterwards.
    Rig r;
    r.Tick(600);
    const uint8_t media = state.media;
    test_down[SWITCH_ASSIGN] = true;
    r.Tick(20);
    test_down[SWITCH_MEDIA] = true;
    r.Tick(4);
    test_down[SWITCH_ASSIGN] = false;
    r.Tick(5);
    test_down[SWITCH_MEDIA] = false;
    r.Tick(30);
    CHECK(state.media == (media + 3) % 4);
    const float feedback = ui.mix_parameter(Ui::MIX_PARAMETER_FEEDBACK);
    *knob = 40000;
    r.Tick(50);
    CHECK(ui.mix_parameter(Ui::MIX_PARAMETER_FEEDBACK) != feedback);
  }
  {
    // While [M] has the knob, [A] is tapped as [M] bounces, too short for the
    // calibration chord: the tap still steps the quality.
    Rig r;
    r.Tick(600);
    const uint8_t media = state.media;
    test_down[SWITCH_ASSIGN] = true;
    r.Tick(20);
    *knob = 40000;
    r.Tick(50);
    test_down[SWITCH_MEDIA] = true;
    r.Tick(3);
    test_down[SWITCH_ASSIGN] = false;
    r.Tick(1);
    test_down[SWITCH_ASSIGN] = true;
    r.Tick(5);
    test_down[SWITCH_MEDIA] = false;
    r.Tick(30);
    CHECK(state.media == (media + 3) % 4);
  }
  // While [M] still has the knob, a pressed [A] does not show the gain meter.
  Rig r;
  r.Tick(600);
  uint8_t quality[3];
  std::copy(&ui.leds_.intensity_[LED_MEDIA_R],
      &ui.leds_.intensity_[LED_MEDIA_R] + 3, quality);
  test_down[SWITCH_ASSIGN] = true;
  r.Tick(20);
  *knob = 40000;
  r.Tick(50);
  test_down[SWITCH_MEDIA] = true;
  r.Tick(4);
  test_down[SWITCH_ASSIGN] = false;
  r.Tick(5);
  CHECK(ui.assignable_cv_pot_[0].editing_hidden_parameter());
  CHECK(std::equal(quality, quality + 3, &ui.leds_.intensity_[LED_MEDIA_R]));
}

int main() {
  InitTestFpu();
  setbuf(stdout, NULL);
  void* flash = mmap(reinterpret_cast<void*>(0x08100000), 0x100000,
      PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
  if (flash == MAP_FAILED) return 2;
  TestMainLoopMatchesHarness();
  TestAutomaticSelfPlay();
  TestGrainIntervalLimit();
  TestMonoStereo();
  TestFrozenQualityLock();
  TestOverwriteIndicator();
  TestTriggerOutput();
  TestStartupBranches();
  TestStorageWarning();
  TestSuppressedStorageChord();
  TestSuppressedMediaPotGesture();
  TestWarningChordDebounceBoundary();
  TestStorageRepair();
  TestFailedBufferLoad();
  TestRestoredBufferEnd();
  TestCallbackCvRouting();
  TestPitchChain();
  TestCodecKeepsClocks();
  TestCodecRestartRetry();
  TestSynthFadeSurvivesTimerReset();
  TestSynthEntryCancelsBackup();
  TestSynthEntryCancelsBackupRetry();
  TestBackupRetryLed();
  TestCodecRestartFade();
  TestSynthStopPreservesReverb();
  TestRejectedCalibrationCue();
  TestUnfinishedCalibrationKept();
  TestCalibrationExitResumesNormalization();
  TestFaultCue();
  TestUncalibratedCvs();
  TestSeedReplugDiscardsDelayedGate();
  TestFactoryCalibrationRepeat();
  TestFactoryCalibrationRestart();
  TestFreezeAtHandoff();
  TestFreezeAtBoot();
  TestLiveFreezeKeepsSynthTimer();
  TestLowSupplyThawInSynthMode();
  TestKnobOwner();
  return test_checker.failures() ? 1 : 0;
}
