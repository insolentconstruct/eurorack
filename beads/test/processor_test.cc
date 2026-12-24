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
// Recording quality and freeze tests through the audio processor.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sys/mman.h>

#include "beads/test/test_checker.h"

#define private public
#include "beads/dsp/processor.h"
#include "beads/settings.h"
#include "beads/ui.h"
#undef private

#include "beads/background_buffer_backup.h"
#include "beads/calibrator.h"
#include "beads/gain_control.h"

#include "beads/test/firmware_shims.h"

using namespace beads;

bool test_down[4] = { };
uint32_t test_writes = 0;
struct Rig {
  Processor processor;
  uint8_t banks[3][262144];
  uint16_t reverb[32768];
  Parameters parameters;
  ModulatedParameter density;
  Processor::MixParameters mix;
  FloatFrame output[12];
  bool same_channels;

  void Init(Processor::Media media,
      bool mono) {
    memset(static_cast<void*>(this), 0, sizeof(*this));
    uint8_t* buffers[] = { banks[0], banks[1], banks[2] };
    processor.Init(buffers, reverb);
    processor.Configure(media, mono);
    parameters.size.base = 0.5f;
    parameters.shape.base = 0.5f;
    density.base = 0.9f;
    mix.dry_wet = 1.0f;
  }
  void Block(bool frozen, float value) {
    FloatFrame input[12];
    bool freeze[12];
    const int size = int(processor.sample_rate()) / 4000;
    for (int i = 0; i < size; ++i) {
      input[i].l = value;
      input[i].r = same_channels ? value : -value;
      freeze[i] = frozen;
    }
    processor.Process(SEED_BUTTON_STATE_ON, NULL, freeze, density,
        parameters, mix, input, output, size);
  }
};

static Rig rig;

template<typename Line>
void CheckQuality(Line& line, int capacity, float step) {
  CHECK(line.MAX_DELAY == capacity);
  const int before = line.write_ptr_;
  rig.Block(false, 0.12345f);
  const int count = int(rig.processor.sample_rate()) /
      (4000 * rig.processor.ratio());
  CHECK(line.write_ptr_ == (before + capacity - count) % capacity);
  const FloatFrame stored = line.Load(before);
  // Bound one quantization step at this input level.
  CHECK(fabsf(stored.l - 0.12345f) <= step);
  CHECK(fabsf(stored.r + 0.12345f) <= step);
  if (step < 0.001f) {
    CHECK(stored.l == floorf(0.12345f / step) * step);
  }
}

void TestDiffuserReconfigure() {
  test_checker.Start("TestDiffuserReconfigure");
  for (int mono = 0; mono < 2; ++mono) {
    rig.Init(Processor::MEDIA_DIGITAL, false);
    rig.processor.set_diffusion(1.0f);
    FloatFrame impulse = { 0.5f, -0.5f };
    rig.processor.diffuser_.Process(&impulse, 1);
    CHECK(fabsf(impulse.l) < 0.1f);  // Diffusion is active.

    rig.processor.Configure(
        mono ? Processor::MEDIA_DIGITAL : Processor::MEDIA_CLEAN_TAPE, mono);
    FloatFrame tail[512] = { };
    rig.processor.diffuser_.Process(tail, 512);
    float peak = 0.0f;
    for (const FloatFrame& frame : tail) {
      peak = std::max(peak, std::max(fabsf(frame.l), fabsf(frame.r)));
    }
    CHECK(peak == 0.0f);
    impulse.l = 0.5f;
    rig.processor.diffuser_.Process(&impulse, 1);
    CHECK(fabsf(impulse.l) < 0.1f);  // The configured amount survives.
  }
}

void TestBrightRecording() {
  test_checker.Start("TestBrightRecording");
  rig.Init(Processor::MEDIA_DIGITAL, false);
  CHECK(rig.processor.sample_rate() == 48000.0f);
  CheckQuality(rig.processor.processor_digital_.stereo_delay_line_,
      192000, 1.0f / 32768.0f);
  rig.Init(Processor::MEDIA_DIGITAL, true);
  CHECK(rig.processor.remaining() == 384000);
}

void TestColdRecording() {
  test_checker.Start("TestColdRecording");
  rig.Init(Processor::MEDIA_VINTAGE_DIGITAL, false);
  CHECK(rig.processor.sample_rate() == 32000.0f);
  CheckQuality(rig.processor.processor_vintage_digital_.stereo_delay_line_,
      256000, 1.0f / 2048.0f);
  rig.Init(Processor::MEDIA_VINTAGE_DIGITAL, true);
  CHECK(rig.processor.remaining() == 512000);
}

void TestSunnyRecording() {
  test_checker.Start("TestSunnyRecording");
  rig.Init(Processor::MEDIA_CLEAN_TAPE, false);
  CHECK(rig.processor.sample_rate() == 48000.0f);
  CHECK(rig.processor.ratio() == 2);
  CHECK(rig.processor.remaining() == 256000);
  for (int i = 0; i < 100; ++i) {
    rig.Block(false, 0.12345f);
  }
  const int pos = *rig.processor.mutable_delay_write_ptr();
  CHECK(pos == 256000 - 600);
  const FloatFrame stored =
      rig.processor.processor_clean_tape_.stereo_delay_line_.Load(pos + 1);
  // Allow two 12-bit steps after the downsampler has settled.
  CHECK(fabsf(stored.l - 0.12345f) < 0.001f);
  rig.mix.dry_wet = 0.0f;
  rig.Block(false, 0.0f);
  rig.Block(false, 0.12345f);
  // Settled dry gain is 0.75, with no recording-rate conversion.
  CHECK(fabsf(rig.output[11].l - 0.75f * 0.12345f) < 0.00001f);
  rig.Init(Processor::MEDIA_CLEAN_TAPE, true);
  CHECK(rig.processor.remaining() == 512000);
}

void TestCassetteRecording() {
  test_checker.Start("TestCassetteRecording");
  rig.Init(Processor::MEDIA_DIRTY_TAPE, false);
  CHECK(rig.processor.sample_rate() == 24000.0f);
  CHECK(rig.processor.wow_and_flutter_.delay_ == 0.0f);
  CheckQuality(rig.processor.processor_dirty_tape_.stereo_delay_line_,
      384000, 0.005f);
  const float delay = rig.processor.wow_and_flutter_.delay_;
  rig.Block(false, 0.12345f);
  CHECK(delay > 0.0f);
  CHECK(rig.processor.wow_and_flutter_.delay_ != delay);
  rig.Init(Processor::MEDIA_DIRTY_TAPE, true);
  CHECK(rig.processor.remaining() == 768000);
}

void TestFreezeGateRecording() {
  test_checker.Start("TestFreezeGateRecording");
  for (int media = 0; media < 4; ++media) {
    rig.Init(Processor::Media(media), false);
    rig.Block(false, 0.25f);
    const int before = *rig.processor.mutable_delay_write_ptr();
    for (int i = 0; i < 100; ++i) {
      rig.Block(true, -0.5f);
    }
    CHECK(*rig.processor.mutable_delay_write_ptr() == before);
    rig.Block(false, -0.5f);
    CHECK(*rig.processor.mutable_delay_write_ptr() < before);
  }
}

void TestFreezeButtonRecording() {
  test_checker.Start("TestFreezeButtonRecording");
  Settings settings;
  GainControl gain;
  Calibrator calibration;
  BackgroundBufferBackup backup;
  Ui ui;
  memset(test_down, 0, sizeof(test_down));
  settings.Init(false);
  ui.Init(&settings, &gain, &calibration, &backup);
  ui.LoadOptions();
  rig.Init(Processor::MEDIA_DIGITAL, false);
  for (int tap = 0; tap < 2; ++tap) {
    for (int down = 1; down >= 0; --down) {
      test_down[SWITCH_FREEZE] = down;
      for (int i = 0; i < 10; ++i) {
        ui.Poll();
        ui.DoEvents();
      }
    }
    CHECK(ui.freeze_button_state() == (tap == 0));
    const int before = *rig.processor.mutable_delay_write_ptr();
    rig.Block(ui.freeze_button_state(), 0.25f);
    CHECK((*rig.processor.mutable_delay_write_ptr() == before) == (tap == 0));
  }
}

void TestFrozenGrains() {
  test_checker.Start("TestFrozenGrains");
  rig.Init(Processor::MEDIA_DIGITAL, false);
  rig.same_channels = true;
  for (int i = 0; i < 17000; ++i) {
    rig.Block(false, 0.25f);
  }
  const int before = *rig.processor.mutable_delay_write_ptr();
  double energy = 0.0;
  double sum = 0.0;
  for (int i = 0; i < 4000; ++i) {
    rig.Block(true, -0.5f);
    for (int j = 0; j < 12; ++j) {
      energy += rig.output[j].l * rig.output[j].l;
      sum += rig.output[j].l;
    }
  }
  CHECK(*rig.processor.mutable_delay_write_ptr() == before);
  // Old positive material survives a full second of negative input.
  CHECK(energy / 48000 > 0.001);
  CHECK(sum / 48000 > 0.02);
}

void TestUnfreezeCrossfade() {
  test_checker.Start("TestUnfreezeCrossfade");
  rig.Init(Processor::MEDIA_DIGITAL, false);
  for (int i = 0; i < 30; ++i) {
    rig.Block(true, 0.25f);
  }
  const int before = *rig.processor.mutable_delay_write_ptr();
  for (int i = 0; i < 23; ++i) {
    rig.Block(false, -0.25f);
  }
  for (int i = 0; i < 276; ++i) {
    const float t = i < 256 ? float(256 - i) / 256.0f : 0.0f;
    const float expected = -0.25f + 0.5f * stmlib::SmoothStep(t);
    const int index = (before + 192000 - i) % 192000;
    const float stored =
        rig.processor.processor_digital_.stereo_delay_line_.Load(index).l;
    // The 16-bit store truncates toward zero.
    CHECK(fabsf(stored - expected) <= 1.0f / 32768.0f);
  }
}

void TestTrimDispatch() {
  test_checker.Start("TestTrimDispatch");
  for (int media = 0; media < 4; ++media) {
    for (int mono = 0; mono < 2; ++mono) {
      rig.Init(Processor::Media(media), mono);
      int* durations[8];
      durations[0] =
          rig.processor.processor_dirty_tape_.mutable_delay_duration(false);
      durations[1] =
          rig.processor.processor_dirty_tape_.mutable_delay_duration(true);
      durations[2] =
          rig.processor.processor_clean_tape_.mutable_delay_duration(false);
      durations[3] =
          rig.processor.processor_clean_tape_.mutable_delay_duration(true);
      durations[4] =
          rig.processor.processor_vintage_digital_.mutable_delay_duration(
              false);
      durations[5] =
          rig.processor.processor_vintage_digital_.mutable_delay_duration(
              true);
      durations[6] =
          rig.processor.processor_digital_.mutable_delay_duration(false);
      durations[7] =
          rig.processor.processor_digital_.mutable_delay_duration(true);
      for (int i = 0; i < 8; ++i) {
        *durations[i] = 100 + i;
      }
      rig.processor.Trim();
      for (int i = 0; i < 8; ++i) {
        CHECK(*durations[i] == (i == media * 2 + mono ? 0 : 100 + i));
      }
      CHECK(*rig.processor.mutable_delay_duration() == 0);
      rig.Block(true, 0.25f);
      CHECK(*rig.processor.mutable_delay_duration() == 0);
      rig.Block(false, 0.25f);
      CHECK(*rig.processor.mutable_delay_duration() ==
          int(rig.processor.sample_rate()) / (4000 * rig.processor.ratio()));
    }
  }
}

template<typename Line>
void CheckTrimGrowth(Line& line) {
  const int capacity = line.MAX_DELAY;
  FloatFrame input;
  input.l = input.r = 0.25f;
  line.Trim();
  for (int i = 0; i < capacity + 2; ++i) {
    line.Write(input, true);
    if (!CHECK(line.duration() == std::min(i, capacity))) {
      return;
    }
    line.Write(input, false);
    if (!CHECK(line.duration() == std::min(i + 1, capacity))) {
      return;
    }
  }
}

void TestTrimGrowth() {
  test_checker.Start("TestTrimGrowth");
  rig.Init(Processor::MEDIA_DIGITAL, false);
  CheckTrimGrowth(rig.processor.processor_dirty_tape_.mono_delay_line_);
  CheckTrimGrowth(rig.processor.processor_dirty_tape_.stereo_delay_line_);
  CheckTrimGrowth(rig.processor.processor_clean_tape_.mono_delay_line_);
  CheckTrimGrowth(rig.processor.processor_clean_tape_.stereo_delay_line_);
  CheckTrimGrowth(rig.processor.processor_vintage_digital_.mono_delay_line_);
  CheckTrimGrowth(rig.processor.processor_vintage_digital_.stereo_delay_line_);
  CheckTrimGrowth(rig.processor.processor_digital_.mono_delay_line_);
  CheckTrimGrowth(rig.processor.processor_digital_.stereo_delay_line_);
}

void TestTimeScan() {
  test_checker.Start("TestTimeScan");
  for (int media = 0; media < 4; ++media) {
    rig.Init(Processor::Media(media), false);
    rig.parameters.time.attenuverter = 1.0f;
    rig.Block(false, 0.25f);
    CHECK(rig.processor.time_scan_.position_ == 0.0f);
    rig.processor.set_time_scan(true);
    rig.Block(true, 0.25f);
    CHECK(rig.processor.time_scan_.position_ > 0.99f);
    const float position = rig.processor.time_scan_.position_;
    rig.parameters.time.attenuverter = 0.0f;
    rig.Block(true, 0.25f);
    CHECK(rig.processor.time_scan_.position_ == position);
    rig.parameters.time.attenuverter = -1.0f;
    rig.Block(true, 0.25f);
    CHECK(rig.processor.time_scan_.position_ < 0.001f);
    const float stopped = rig.processor.time_scan_.position_;
    rig.parameters.time.has_cv = true;
    rig.Block(true, 0.25f);
    CHECK(rig.processor.time_scan_.position_ == stopped);
    rig.parameters.time.has_cv = false;
    rig.processor.delay_mode_transition_ = 0.1f;
    rig.Block(true, 0.25f);
    CHECK(rig.processor.time_scan_.position_ == stopped);
  }
  static FloatFrame reference[2048][12];
  for (int media = 0; media < 4; ++media) {
    bool different = false;
    for (int enabled = 0; enabled < 2; ++enabled) {
      rig.Init(Processor::Media(media), false);
      rig.processor.Trim();
      stmlib::Random::Seed(0x12345678);
      for (int block = 0; block < 4000; ++block) {
        rig.Block(false, sinf(float(block) * 0.073f) * 0.3f);
      }
      rig.parameters.time.base = 0.5f;
      rig.parameters.time.attenuverter = 0.8f;
      rig.processor.set_time_scan(enabled);
      for (int block = 0; block < 2048; ++block) {
        rig.Block(true, 0.0f);
        const size_t bytes = size_t(rig.processor.sample_rate() / 4000) *
            sizeof(FloatFrame);
        if (!enabled) {
          memcpy(reference[block], rig.output, bytes);
        } else {
          different |= memcmp(reference[block], rig.output, bytes) != 0;
        }
      }
    }
    CHECK(different);
  }
  TimeScan scan;
  scan.Init();
  RandomizedParameter time = { 0.5f, -1.0f, 0.0f, false };
  scan.Process(1.0f, &time);
  CHECK(time.base == 0.75f && time.attenuverter == 0.0f && time.has_cv);
  time.attenuverter = 1.0f;
  scan.Process(1.0f, &time);
  CHECK(time.base == 0.75f);
}

// A fast SEED clock tracked in granular mode stops being tracked in delay
// mode, with or without the options, so one stopped there fires no grain or
// gate on return (#491).
void TestDelayModeEndsClockTracking() {
  test_checker.Start("TestDelayModeEndsClockTracking");
  for (int options = 0; options < 2; ++options) {
    rig.Init(Processor::MEDIA_DIGITAL, false);
    rig.processor.set_delay_crossfade(options);
    rig.density.base = 1.0f;
    FloatFrame input[12] = { };
    bool freeze[12] = { };
    const int size = int(rig.processor.sample_rate()) / 4000;
    stmlib::GateFlags seed[12];
    for (int block = 0; block < 400; ++block) {
      for (int i = 0; i < size; ++i) {
        const int phase = (block * size + i) % 480;
        seed[i] = phase == 0 ? stmlib::GATE_FLAG_HIGH | stmlib::GATE_FLAG_RISING
            : phase < 240 ? stmlib::GATE_FLAG_HIGH : stmlib::GATE_FLAG_LOW;
      }
      rig.processor.Process(SEED_BUTTON_STATE_LOCKED, seed, freeze,
          rig.density, rig.parameters, rig.mix, input, rig.output, size);
    }
    CHECK(rig.processor.trigger_generator_.audio_rate_);
    // Stopped high, then delay mode at once, well within the timeout.
    std::fill(&seed[0], &seed[12], stmlib::GATE_FLAG_HIGH);
    rig.parameters.size.base = 1.0f;
    rig.processor.delay_mode_transition_ = 0.001f;
    rig.processor.Process(SEED_BUTTON_STATE_LOCKED, seed, freeze,
        rig.density, rig.parameters, rig.mix, input, rig.output, size);
    CHECK(!rig.processor.trigger_generator_.audio_rate_);
    CHECK(!rig.processor.trigger_generator_.accept_pulse_);
  }
}

// OUT R with a quiet grain clock, so only Add edges at the given samples make
// grains. Returns the samples it stays high over the given blocks.
int AddedGateSamples(int blocks, int first_edge, int second_edge) {
  const int size = int(rig.processor.sample_rate()) / 4000;
  FloatFrame input[12] = { };
  bool freeze[12] = { };
  int high = 0;
  for (int block = 0; block < blocks; ++block) {
    stmlib::GateFlags seed[12] = { };
    for (int i = 0; i < size; ++i) {
      if (block * size + i == first_edge || block * size + i == second_edge) {
        seed[i] = stmlib::GATE_FLAG_HIGH | stmlib::GATE_FLAG_RISING;
      }
    }
    rig.processor.Process(SEED_BUTTON_STATE_ADD, seed, freeze, rig.density,
        rig.parameters, rig.mix, input, rig.output, size);
    for (int i = 0; i < size; ++i) {
      high += rig.output[i].r < -0.5f;
    }
  }
  return high;
}

void InitGateOutput(bool options) {
  rig.Init(Processor::MEDIA_DIGITAL, false);
  rig.processor.set_gentle_mix(options);
  rig.density.base = 0.5f;
  rig.mix.output_gate = true;
}

// A divided-out edge does not cut the 1 ms gate of the edge before it (#581).
void TestOutputDivisionKeepsGateLength() {
  test_checker.Start("TestOutputDivisionKeepsGateLength");
  InitGateOutput(false);
  rig.processor.set_output_division(2);
  CHECK(AddedGateSamples(12, 0, 24) == 48);
  // Edge 0 passed, edge 24 did not; the next passes and the last does not.
  CHECK(AddedGateSamples(12, 0, 96) == 48);
}

// OUT R over the first blocks of delay mode, after a block with the given edge.
int DelayEntrySamples(bool options, int edge) {
  InitGateOutput(options);
  AddedGateSamples(1, edge, -1);
  rig.parameters.size.base = 1.0f;
  rig.processor.delay_mode_transition_ = 0.001f;
  // Taps past half way, so the tap gate is low over these blocks.
  for (int i = 0; i < DelayController::NUM_TAPS; ++i) {
    rig.processor.delay_controller_.tap_envelope_[i].phase_ = 0.75f;
  }
  const int high = AddedGateSamples(8, -1, -1);
  CHECK(rig.processor.delay_active());
  rig.parameters.size.base = 0.5f;
  rig.processor.ResetDelayTransition();
  return high;
}

// A gate interrupted by delay mode, a held engine, a reconfiguration, audio
// output or an engine swap does not come back later (#581). Delay mode's taps
// are not held high by it either.
void TestAddedGateDoesNotReturn() {
  test_checker.Start("TestAddedGateDoesNotReturn");
  for (int options = 0; options < 2; ++options) {
    const int taps = DelayEntrySamples(options, -1);
    CHECK(taps < 8 * 12);
    CHECK(DelayEntrySamples(options, 0) == taps);
    for (int pause = 0; pause < 6; ++pause) {
      InitGateOutput(options);
      // One block of an added gate, with 36 samples still to run.
      CHECK(AddedGateSamples(1, 0, -1) == 12);
      if (pause == 1) {
        rig.parameters.size.base = 1.0f;
        rig.processor.delay_mode_transition_ = 0.001f;
        AddedGateSamples(8, -1, -1);
        CHECK(rig.processor.delay_active());
        rig.parameters.size.base = 0.5f;
        rig.processor.ResetDelayTransition();
      } else if (pause == 2) {
        rig.processor.HoldClock(12, 0);
      } else if (pause == 3) {
        rig.processor.Configure(Processor::MEDIA_DIGITAL, false);
      } else if (pause == 4) {
        // An edge on the last sample of a block of audio output.
        rig.mix.output_gate = false;
        AddedGateSamples(1, 11, -1);
        rig.mix.output_gate = true;
      } else if (pause == 5) {
        rig.processor.EndClockTracking();
      }
      CHECK(AddedGateSamples(8, -1, -1) == (pause ? 0 : 36));
    }
  }
}

int main() {
  if (!CHECK(mmap(reinterpret_cast<void*>(0x08100000), 0x100000,
      PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED,
      -1, 0) == reinterpret_cast<void*>(0x08100000))) {
    return 1;
  }
  TestOutputDivisionKeepsGateLength();
  TestAddedGateDoesNotReturn();
  TestTimeScan();
  TestTrimDispatch();
  TestTrimGrowth();
  TestDiffuserReconfigure();
  TestBrightRecording();
  TestFreezeButtonRecording();
  TestFreezeGateRecording();
  TestFrozenGrains();
  TestColdRecording();
  TestSunnyRecording();
  TestCassetteRecording();
  TestUnfreezeCrossfade();
  TestDelayModeEndsClockTracking();
  return test_checker.failures() ? 1 : 0;
}
