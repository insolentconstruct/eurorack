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
// Grain controls and seeded attenurandomizers.

#include <algorithm>
#include <climits>
#include <cmath>
#include <stdint.h>

#include "beads/test/test_checker.h"

#define private public
#define protected public
#include "beads/dsp/processor.h"
#include "beads/test/legacy_delay_grain.h"
#undef protected
#undef private

// ADC transfers are inert; channel filtering and calibration are firmware.
struct ADC_HandleTypeDef { };
struct DMA_HandleTypeDef { };
struct TIM_HandleTypeDef { };
#define BEADS_TEST_COMMON_STUBS_BEADS_DRIVERS_CV_ADC_H_
#define private public
#include "../drivers/cv_adc.h"
#include "beads/cv_reader.h"
#undef private
#include "beads/cv_reader.cc"

#define BEADS_TEST_CV_SHIMS
#define BEADS_TEST_CHANNEL_SHIMS_ONLY
#include "beads/test/firmware_shims.h"

namespace beads {

uint16_t CvAdc::values_[CV_ADC_CHANNEL_LAST];
bool CvAdc::calibrated_ = true;
uint16_t PotsAdc::values_[POTS_ADC_CHANNEL_LAST];
bool CvAdc::Init() { return true; }
void CvAdc::Convert() { }
bool PotsAdc::Init() { return true; }
void PotsAdc::Convert() { }
void PotsAdc::StartMuxedPotsConversion() { }

}  // namespace beads

using namespace beads;

struct TaggedLine {
  enum { MAX_DELAY = 960000, NUM_CHANNELS = 2 };
  mutable float age;
  bool frozen() const { return true; }
  int duration() const { return MAX_DELAY; }
  int write_ptr() const { return 0; }
  template<int method>
  FloatFrame Read(int delay, float fraction) const {
    age = float(delay) + fraction;
    FloatFrame result;
    result.l = result.r = age / MAX_DELAY;
    return result;
  }
};

struct TrimmedLine {
  enum { MAX_DELAY = 262144, NUM_CHANNELS = 2 };
  int length;
  bool freeze;
  mutable float age;
  bool frozen() const { return freeze; }
  int duration() const { return length; }
  template<int method>
  FloatFrame Read(int delay, float fraction) const {
    age = float(delay) + fraction;
    FloatFrame result;
    result.l = sinf(age * 0.1f);
    result.r = cosf(age * 0.07f);
    return result;
  }
};

const float kTrimSampleRate = 48000.0f;
const float kTrimDuration = 4000.0f;
// Attack <= 2 ms, release 10 ms, sustain >= 2 samples.
// Allow four samples for phase rounding at these durations.
const float kTrimEnvelopeExtra = 0.012f * kTrimSampleRate + 2.0f + 4.0f;

const int kTrimLengths[] = { 0, 1, 3, 16, 128, 512, 1024, 4096, 200000 };
const float kTrimPitches[] = { -4.0f, -1.7f, -0.5f, 0.12345f, 0.5f,
    0.9999f, 1.0f, 1.0001f, 1.7f, 4.0f };

void TestTrimGrainBounds() {
  test_checker.Start("TestTrimGrainBounds");
  for (int frozen = 0; frozen < 2; ++frozen) {
    for (size_t pitch = 0;
        pitch < sizeof(kTrimPitches) / sizeof(float); ++pitch) {
      for (size_t length = 0;
          length < sizeof(kTrimLengths) / sizeof(int); ++length) {
        TrimmedLine line;
        line.length = kTrimLengths[length];
        line.freeze = frozen;
        line.age = 0.0f;
        DelayGrain grain;
        grain.Init(kTrimSampleRate);
        const float consumption = kTrimPitches[pitch] - (frozen ? 0.0f : 1.0f);
        const float intended = consumption == 0.0f ? kTrimDuration :
            std::min(kTrimDuration, line.length / fabsf(consumption));
        grain.Start(&line, float(line.length) * 0.5f, kTrimPitches[pitch],
            kTrimDuration, 0.5f, 1.0f, 0.5f, 0.0f);
        const float start = float(grain.initial_delay_) / 1024.0f;
        const float end = start - intended * consumption;
        CHECK(start >= 0.0f && start <= line.length);
        CHECK(end >= -0.001f && end <= line.length + 0.001f);
        CHECK(grain.remaining_samples() == int(intended));
        const float margin = kTrimEnvelopeExtra * fabsf(consumption) + 6.0f;
        int elapsed = 0;
        while (elapsed < int(intended + kTrimEnvelopeExtra) && !grain.done()) {
          FloatFrame out;
          out.l = out.r = 0.0f;
          grain.Render<HEAD_CROSSING_POLICY_STOP, true>(&line, &out);
          CHECK(line.age >= 0.0f && line.age < line.MAX_DELAY);
          CHECK(line.age <= line.length + margin);
          ++elapsed;
        }
        CHECK(grain.done());
        CHECK(grain.remaining_samples() == 0);
      }
    }
  }
}

void TestUntrimmedGrainRender() {
  test_checker.Start("TestUntrimmedGrainRender");
  for (int frozen = 0; frozen < 2; ++frozen) {
    for (int pitch = -4; pitch <= 4; ++pitch) {
      for (int time = 0; time < 3; ++time) {
        TrimmedLine line;
        line.length = line.MAX_DELAY;
        line.freeze = frozen;
        line.age = 0.0f;
        DelayGrain grain;
        LegacyDelayGrain original;
        grain.Init(48000.0f);
        original.Init(48000.0f);
        const float delay = float(time) * 4000.0f + 64.0f;
        const float pan = time & 1 ? 0.7f : 0.3f;
        const float duration = time == 2 ? 600000.0f : 20000.0f;
        grain.Start(&line, delay, float(pitch) * 0.5f,
            duration, 0.5f, 0.75f, pan, 0.25f);
        original.Start(&line, delay, float(pitch) * 0.5f,
            duration, 0.5f, 0.75f, pan, 0.25f);
        for (int i = 0; i < int(duration) * 2 &&
            (!grain.done() || !original.done()); ++i) {
          FloatFrame out, reference;
          out.l = out.r = reference.l = reference.r = 0.0f;
          grain.Render<HEAD_CROSSING_POLICY_STOP, true>(&line, &out);
          original.Render<HEAD_CROSSING_POLICY_STOP, true>(&line, &reference);
          if (!CHECK(memcmp(&out, &reference, sizeof(out)) == 0) ||
              !CHECK(grain.done() == original.done())) {
            break;
          }
        }
        CHECK(grain.done() && original.done());
      }
    }
  }
}

void TestPlayingGrainSurvivesTrim() {
  test_checker.Start("TestPlayingGrainSurvivesTrim");
  TrimmedLine line;
  line.length = line.MAX_DELAY;
  line.freeze = true;
  line.age = 0.0f;
  DelayGrain grain;
  LegacyDelayGrain original;
  grain.Init(48000.0f);
  original.Init(48000.0f);
  grain.Start(&line, 4000.0f, -1.0f, 1000.0f,
      0.5f, 1.0f, 0.5f, 0.0f);
  original.Start(&line, 4000.0f, -1.0f, 1000.0f,
      0.5f, 1.0f, 0.5f, 0.0f);
  line.length = 0;
  for (int i = 0; i < 2000; ++i) {
    FloatFrame out, reference;
    out.l = out.r = reference.l = reference.r = 0.0f;
    grain.Render<HEAD_CROSSING_POLICY_STOP, true>(&line, &out);
    original.Render<HEAD_CROSSING_POLICY_STOP, true>(&line, &reference);
    CHECK(memcmp(&out, &reference, sizeof(out)) == 0);
  }
  CHECK(grain.done());
}

void TestGrainTimeAndDirection() {
  test_checker.Start("TestGrainTimeAndDirection");
  Parameters p = { };
  p.size.base = 0.5f;
  TriggerGenerator::Output trigger = { };
  trigger.trigger = true;
  trigger.regularity = 1.0f;
  TaggedLine line;
  float ages[2];
  for (int i = 0; i < 2; ++i) {
    DelayGranularPlayer player;
    player.Init(48000.0f);
    p.time.base = float(i);
    FloatFrame out;
    out.l = 0.0f;
    out.r = 0.0f;
    player.Render(&line, trigger, p, &out);
    ages[i] = line.age;
    CHECK(ages[i] > 0.0f && ages[i] < TaggedLine::MAX_DELAY);
  }
  CHECK(ages[1] > ages[0] + 900000.0f);
  for (int i = 0; i < 2; ++i) {
    DelayGranularPlayer player;
    player.Init(48000.0f);
    p.time.base = 0.5f;
    p.size.base = i ? 0.5f : 0.0f;
    FloatFrame out;
    out.l = 0.0f;
    out.r = 0.0f;
    player.Render(&line, trigger, p, &out);
    float first = line.age;
    trigger.trigger = false;
    player.Render(&line, trigger, p, &out);
    CHECK(line.age - first == (i ? -1.0f : 1.0f));
    trigger.trigger = true;
  }
  // Active grains retain their start parameters until another trigger.
  DelayGranularPlayer changed, reference;
  changed.Init(48000.0f);
  reference.Init(48000.0f);
  p.time.base = 0.5f;
  p.size.base = 0.5f;
  Parameters original = p;
  for (int i = 0; i < 100; ++i) {
    trigger.trigger = i == 0;
    FloatFrame a;
    a.l = 0.0f;
    a.r = 0.0f;
    FloatFrame b = a;
    stmlib::Random::Seed(123);
    changed.Render(&line, trigger, p, &a);
    stmlib::Random::Seed(123);
    reference.Render(&line, trigger, original, &b);
    CHECK(a.l == b.l && a.r == b.r);
    p.time.base = 0.9f;
    p.size.base = 0.0f;
    p.pitch.base = 24.0f;
    p.shape.base = 1.0f;
  }

}

void TestGrainDuration() {
  test_checker.Start("TestGrainDuration");
  DelayGranularPlayer player;
  const float rates[] = { 24000.0f, 32000.0f, 48000.0f };
  for (int r = 0; r < 3; ++r) {
    player.Init(rates[r]);
    CHECK(fabsf(player.ComputeGrainDuration(0.0f) / rates[r] - 4.0f)
        < 0.001f);
    CHECK(fabsf(player.ComputeGrainDuration(1.0f) / rates[r] - 4.0f)
        < 0.001f);
    CHECK(fabsf(player.ComputeGrainDuration(1.0f / 3.0f) / rates[r]
        - 0.0078125f) < 0.00001f);
    float previous = 0.0f;
    for (int i = 0; i <= 100; ++i) {
      const float duration = player.ComputeGrainDuration(
          1.0f / 3.0f + float(i) / 150.0f);
      CHECK(duration >= previous);
      previous = duration;
    }
    previous = 0.0f;
    for (int i = 100; i >= 0; --i) {
      const float duration = player.ComputeGrainDuration(float(i) / 300.0f);
      CHECK(duration >= previous);
      previous = duration;
    }
  }
}

void TestGrainShape() {
  test_checker.Start("TestGrainShape");
  for (int direction = -1; direction <= 1; direction += 2) {
    TaggedLine line;
    int attacks[2] = { 0, 0 };
    for (int shape = 0; shape < 2; ++shape) {
      DelayGrain grain;
      grain.Init(48000.0f);
      grain.Start(&line, 480000.0f, float(direction), 4800.0f,
          shape ? 1.0f : 2.0f / 3.0f, 1.0f, 0.5f, 0.0f);
      float peak = 0.0f;
      for (int i = 0; i < 6000; ++i) {
        FloatFrame out;
        out.l = 0.0f;
        out.r = 0.0f;
        grain.Render<HEAD_CROSSING_POLICY_STOP, false>(&line, &out);
        float envelope = out.l / (line.age / TaggedLine::MAX_DELAY);
        if (envelope > peak) {
          peak = envelope;
          attacks[shape] = i;
        }
      }
      CHECK(grain.done());
    }
    CHECK(attacks[0] > 2350 && attacks[0] < 2450);
    CHECK(attacks[1] > 4750 && attacks[1] < 4850);
  }
}

void TestPitchNotches() {
  test_checker.Start("TestPitchNotches");
  PotChannel pot;
  pot.Init(PotChannel::LAW_DETUNE, 1.0f, 0.0f);
  const float intervals[] = { 0.0f, 1.0f, 3.0f, 4.0f, 7.0f, 12.0f };
  for (int sign = -1; sign <= 1; sign += 2) {
    for (int i = 0; i < 6; ++i) {
      for (int j = 1; j <= 2; ++j) {
        pot.Process(uint16_t(32768.0f *
            (1.0f + sign * (float(i) + float(j) * 0.1f) / 6.0f)));
        CHECK(fabsf(pot.value() - sign * intervals[i]) < 0.00001f);
      }
    }
  }
  pot.Process(0);
  CHECK(pot.value() == -24.0f);
  pot.Process(65535);
  CHECK(fabsf(pot.value() - 24.0f) < 0.001f);
}

// The smooth law passes through the same intervals with no plateaus (#43).
void TestSmoothPitchLaw() {
  test_checker.Start("TestSmoothPitchLaw");
  PotChannel pot;
  pot.Init(PotChannel::LAW_DETUNE_SMOOTH, 1.0f, 0.0f);
  const float intervals[] = { 0.0f, 1.0f, 3.0f, 4.0f, 7.0f, 12.0f, 24.0f };
  for (int sign = -1; sign <= 1; sign += 2) {
    for (int i = 0; i < 6; ++i) {
      // Inside each stock plateau the knob now moves the pitch.
      pot.Process(uint16_t(32768.0f * (1.0f + sign * (i + 0.2f) / 6.0f)));
      const float expected = sign * (intervals[i] +
          0.2f * (intervals[i + 1] - intervals[i]));
      CHECK(fabsf(pot.value() - expected) < 0.01f);
    }
  }
  float previous = -25.0f;
  for (int raw = 0; raw < 65536; raw += 64) {
    pot.Process(uint16_t(raw));
    CHECK(pot.value() > previous);
    previous = pot.value();
  }
  pot.Process(0);
  CHECK(pot.value() == -24.0f);
  pot.Process(65535);
  CHECK(fabsf(pot.value() - 24.0f) < 0.01f);
}

void TestPatchedAndNoon() {
  test_checker.Start("TestPatchedAndNoon");
  RandomizedParameter p = { 0.25f, 0.0f, 0.5f, true };
  for (int i = 0; i <= 4; ++i) {
    p.attenuverter = float(i) / 4.0f;
    CHECK(p.value() == 0.25f + float(i) / 8.0f);
  }
  p.attenuverter = 0.0f;
  for (int patched = 0; patched < 2; ++patched) {
    p.has_cv = patched;
    for (int i = 0; i < 100; ++i) {
      stmlib::Random::Seed(i + 1);
      p.cv = float(i) - 50.0f;
      CHECK(p.value() == p.base);
    }
  }
  p.has_cv = true;
  p.base = 0.0f;
  p.attenuverter = 1.0f;
  p.cv = 0.0f;
  float rate = p.pitch_value();
  p.cv = 12.0f;
  CHECK(fabsf(p.pitch_value() / rate - 2.0f) < 0.001f);
  for (int sign = -1; sign <= 1; sign += 2) {
    p.has_cv = false;
    p.attenuverter = float(sign);
    p.base = 0.0f;
    stmlib::Random::Seed(123);
    rate = p.pitch_value();
    p.base = 12.0f;
    stmlib::Random::Seed(123);
    CHECK(fabsf(p.pitch_value() / rate - 2.0f) < 0.001f);
  }
}

void TestPatchedRandomDepth() {
  test_checker.Start("TestPatchedRandomDepth");
  stmlib::Random::Seed(456);
  RandomizedParameter p = { 0.5f, -0.5f, -1.0f, true };
  for (int i = 0; i < 100; ++i) {
    CHECK(p.value() == 0.5f);
  }
  float spread = 0.0f;
  for (int i = 1; i <= 100; ++i) {
    stmlib::Random::Seed(i);
    p.cv = 0.25f;
    float small = p.value() - p.base;
    stmlib::Random::Seed(i);
    p.cv = 0.5f;
    float large = p.value() - p.base;
    CHECK(fabsf(large - 2.0f * small) < 0.000001f);
    CHECK(fabsf(large) <= 0.25f);
    spread = std::max(spread, fabsf(large));
  }
  // The peaky distribution exceeds 0.2 (0.05 here) on about 60% of draws.
  CHECK(spread > 0.05f);
}

void TestInternalDistributions() {
  test_checker.Start("TestInternalDistributions");
  const int kDraws = 40000;
  int bins[10] = { };
  int centres[2] = { 0, 0 };
  for (int mode = 0; mode < 2; ++mode) {
    RandomizedParameter p = { 0.5f, mode ? -0.25f : 0.25f, 0.0f, false };
    stmlib::Random::Seed(0x12345678);
    for (int i = 0; i < kDraws; ++i) {
      float v = p.value(NULL, 0, 1.0f, false) - p.base;
      CHECK(fabsf(v) <= (mode ? 0.75f : 0.25f));
      if (fabsf(v) < (mode ? 0.075f : 0.025f)) {
        ++centres[mode];
      }
      if (!mode) {
        ++bins[std::min(int((v + 0.25f) * 20.0f), 9)];
      }
    }
  }
  // Uniform bins expect 4000; tolerance exceeds six standard deviations.
  for (int i = 0; i < 10; ++i) {
    CHECK(bins[i] > 3600 && bins[i] < 4400);
  }
  CHECK(centres[0] > 3600 && centres[0] < 4400);
  CHECK(centres[1] > 11000 && centres[1] < 16000);
}

void TestAttenurandomizerLaw() {
  test_checker.Start("TestAttenurandomizerLaw");
  PotChannel pot;
  pot.Init(PotChannel::LAW_ATTENUVERTER, 1.0f, 0.0f);
  float previous = -2.0f;
  for (int raw = 0; raw <= 65535; raw += 257) {
    pot.Process(raw);
    CHECK(pot.value() >= previous);
    if (raw >= 30802 && raw <= 34734) {
      CHECK(pot.value() == 0.0f);
    }
    previous = pot.value();
  }
  pot.Process(0);
  CHECK(pot.value() == -1.0f);
  pot.Process(65535);
  CHECK(pot.value() > 0.999f);
  pot.Process(49152);
  CHECK(fabsf(pot.value() - 0.23404255f) < 0.000001f);
}

void TestSharedRandomStream() {
  test_checker.Start("TestSharedRandomStream");
  RandomizedParameter a = { 0.5f, 1.0f, 0.0f, false };
  RandomizedParameter b = { 0.5f, 1.0f, 0.0f, false };
  stmlib::Random::Seed(123);
  float first = a.value();
  float second = b.value();
  stmlib::Random::Seed(123);
  CHECK(b.value() == first);
  CHECK(a.value() == second);
  CHECK(first != second);
}

// Real Processor path with a frozen, nonzero digital recording.
static Processor processor;
static uint8_t banks[3][256 * 1024];
static uint16_t reverb_buffer[32768];
static Parameters parameters;

void InitProcessor() {
  uint8_t* buffers[] = { banks[0], banks[1], banks[2] };
  processor.Init(buffers, reverb_buffer);
  processor.Configure(Processor::MEDIA_DIGITAL, false);
  parameters = Parameters();
  parameters.time.base = 0.5f;
  parameters.size.base = 0.8f;
  parameters.shape.base = 0.0f;
  int16_t* samples = reinterpret_cast<int16_t*>(banks);
  for (size_t i = 0; i < sizeof(banks) / sizeof(int16_t); ++i) {
    samples[i] = 4096;
  }
  stmlib::Random::Seed(12345);
}

FloatFrame ProcessSample(
    bool trigger, float density_base, bool external) {
  const bool freeze = true;
  const stmlib::GateFlags gate = trigger
      ? static_cast<stmlib::GateFlags>(
          stmlib::GATE_FLAG_RISING | stmlib::GATE_FLAG_HIGH)
      : stmlib::GATE_FLAG_LOW;
  ModulatedParameter density;
  density.base = density_base;
  density.cv = 0.0f;
  Processor::MixParameters mix;
  mix.feedback = 0.0f;
  mix.dry_wet = 1.0f;
  mix.reverb_amount = 0.0f;
  mix.output_gate = false;
  FloatFrame input;
  input.l = 0.0f;
  input.r = 0.0f;
  FloatFrame output;
  processor.Process(
      external ? SEED_BUTTON_STATE_OFF : SEED_BUTTON_STATE_ON,
      external ? &gate : NULL,
      &freeze, density,
      parameters, mix, &input, &output, 1);
  return output;
}

DelayGranularPlayer& Player() {
  return processor.processor_digital_.granular_player_;
}

void TestMonophonicGrains() {
  test_checker.Start("TestMonophonicGrains");
  for (int interval = 48; interval <= 480; interval *= 10) {
    DelayGranularPlayer player;
    player.Init(48000.0f);
    TaggedLine line;
    for (int j = 0; j < 32; ++j) {
      player.grain_[j].Start(&line, 480000.0f, 1.0f, 48000.0f,
          0.0f, 1.0f, 0.5f, 0.0f);
    }
    player.grain_interval_ = interval;
    DelayGrain* candidate = player.grain_priority_list_[1];
    DelayGrain* fresh = player.grain_priority_list_[0];
    player.SortGrainList(true);
    CHECK(candidate->remaining_samples() == std::min(interval, 240));
    CHECK(fresh->remaining_samples() > 240);
    for (int j = 1; j < 31; ++j) {
      CHECK(player.grain_priority_list_[j]->remaining_samples() == 240);
    }
  }
  for (int mono = 0; mono < 2; ++mono) {
    for (int interval = 48; interval <= 480; interval *= 10) {
      InitProcessor();
      // Fill the priority list before switching modes.
      for (int i = 0; i < 32; ++i) {
        ProcessSample(true, 0.48f, true);
        ProcessSample(false, 0.48f, true);
      }
      for (int i = 0; i < interval; ++i) {
        ProcessSample(false, 0.48f, true);
      }
      DelayGrain* candidate = Player().grain_priority_list_[1];
      const int elapsed = Player().grain_interval_;
      parameters.monophonic_mode = mono;
      ProcessSample(true, 0.48f, true);
      if (mono) {
        CHECK(candidate->remaining_samples() <= std::min(elapsed, 240));
        for (int j = 0; j < 31; ++j) {
          CHECK(Player().grain_priority_list_[j]->remaining_samples() <= 240);
        }
      }
      for (int i = 0; i < 241; ++i) {
        ProcessSample(false, 0.48f, true);
      }
      int active = 0;
      for (int j = 0; j < 32; ++j) {
        active += !Player().grain_[j].done();
      }
      CHECK(mono ? active == 1 : active > 20);
    }
  }
  for (int shape = 0; shape < 2; ++shape) {
    InitProcessor();
    parameters.monophonic_mode = true;
    parameters.shape.base = float(shape) / 3.0f;
    float peak = 0.0f;
    for (int i = 0; i < 9600; ++i) {
      FloatFrame output = ProcessSample(i % 2400 == 0, 0.48f, true);
      peak = std::max(peak, fabsf(output.l));
    }
    CHECK(peak > 0.01f);
  }
}

void TestProcessorGrainLatch() {
  test_checker.Start("TestProcessorGrainLatch");
  InitProcessor();
  ProcessSample(true, 0.48f, true);
  DelayGrain& grain = Player().grain_[0];
  const int speed = grain.speed_;
  const int initial_delay = grain.initial_delay_;
  const float attack = grain.envelope_.phase_increment_[0];
  const float release = grain.envelope_.phase_increment_[2];
  const int remaining = grain.remaining_samples();
  CHECK(!grain.done());
  for (int i = 0; i < 100; ++i) {
    parameters.time.base = 0.9f;
    parameters.size.base = 0.0f;
    parameters.pitch.base = 12.0f;
    parameters.shape.base = 1.0f;
    parameters.time.cv = 0.3f;
    parameters.time.has_cv = true;
    parameters.time.attenuverter = 1.0f;
    ProcessSample(false, 0.48f, true);
    CHECK(grain.speed_ == speed);
    CHECK(grain.initial_delay_ == initial_delay);
    CHECK(grain.envelope_.phase_increment_[0] == attack);
    CHECK(grain.envelope_.phase_increment_[2] == release);
  }
  CHECK(grain.remaining_samples() == remaining - 100);
  ProcessSample(true, 0.48f, true);
  DelayGrain& next = Player().grain_[1];
  CHECK(!next.done());
  CHECK(next.speed_ == -2 * speed);
  CHECK(next.initial_delay_ != initial_delay);
  CHECK(next.envelope_.phase_increment_[0] != attack);
}

void TestProcessorEnvelopeCompletion() {
  test_checker.Start("TestProcessorEnvelopeCompletion");
  InitProcessor();
  parameters.size.base = 1.0f / 3.0f;
  parameters.shape.base = 2.0f / 3.0f;
  ProcessSample(true, 0.48f, true);
  DelayGrain& first = Player().grain_[0];
  float peak = 0.0f;
  for (int i = 0; i < 1000; ++i) {
    FloatFrame output = ProcessSample(false, 0.48f, true);
    peak = std::max(peak, output.l);
  }
  CHECK(peak > 0.01f);
  CHECK(first.envelope_.done());
  CHECK(first.done());
  CHECK(first.remaining_samples() == 0);
  for (int i = 0; i < 100; ++i) {
    FloatFrame output = ProcessSample(false, 0.48f, true);
    CHECK(output.l == 0.0f && output.r == 0.0f);
  }
  ProcessSample(true, 0.48f, true);
  CHECK(!Player().grain_[1].done());
  CHECK(first.done());
}

void TestProcessorVoiceRelease() {
  test_checker.Start("TestProcessorVoiceRelease");
  InitProcessor();
  for (int i = 0; i < 20; ++i) {
    ProcessSample(i == 0, 0.48f, true);
  }
  DelayGrain& grain = Player().grain_[0];
  CHECK(grain.voice_stealing_envelope_.value_ == 1.0f);
  // A full rotation brings the sounding voice into the safety set.
  for (int i = 0; i < 28; ++i) {
    ProcessSample(true, 0.48f, true);
    ProcessSample(false, 0.48f, true);
  }
  CHECK(grain.voice_stealing_envelope_.decrement_ > 0.0f);
  float previous = grain.voice_stealing_envelope_.value_;
  CHECK(previous > 0.0f && previous < 1.0f);
  for (int i = 0; i < 10; ++i) {
    FloatFrame output = ProcessSample(false, 0.48f, true);
    const float value = grain.voice_stealing_envelope_.value_;
    CHECK(value > 0.0f && value < previous);
    CHECK(output.l > 0.0f);
    previous = value;
  }
  for (int i = 0; i < 5000; ++i) {
    ProcessSample(false, 0.48f, true);
  }
  CHECK(grain.done());
}

void TestProcessorVoiceSaturation() {
  test_checker.Start("TestProcessorVoiceSaturation");
  InitProcessor();
  int max_musical = 0;
  int max_safety = 0;
  int max_active = 0;
  for (int i = 0; i < 20000; ++i) {
    ProcessSample(i % 240 == 0, 0.48f, true);
    int musical = 0;
    int safety = 0;
    for (int j = 0; j < Player().NUM_GRAINS; ++j) {
      DelayGrain& grain = Player().grain_[j];
      if (!grain.done()) {
        if (grain.voice_stealing_envelope_.decrement_ > 0.0f) {
          ++safety;
        } else {
          ++musical;
        }
      }
    }
    max_musical = std::max(max_musical, musical);
    max_safety = std::max(max_safety, safety);
    max_active = std::max(max_active, musical + safety);
  }
  printf("Voice maxima: musical=%d safety=%d active=%d\n",
      max_musical, max_safety, max_active);
  CHECK(Player().NUM_GRAINS == 32);
  CHECK(max_musical == 28);
  CHECK(max_safety >= 2);
  CHECK(max_active >= 30 && max_active <= 32);
}

void TestProcessorRandomPan() {
  test_checker.Start("TestProcessorRandomPan");
  for (int mode = 0; mode < 5; ++mode) {
    InitProcessor();
    RandomizedParameter* controls[] = {
      &parameters.time, &parameters.size,
      &parameters.shape, &parameters.pitch
    };
    if (mode >= 1 && mode <= 4) {
      controls[mode - 1]->attenuverter = 0.1f;
    }
    float minimum = 10.0f;
    float maximum = -10.0f;
    for (int i = 0; i < 20; ++i) {
      ProcessSample(true, 0.48f, true);
      DelayGrain& grain = Player().grain_[i];
      float balance = grain.gain_[0][0] - grain.gain_[1][1];
      minimum = std::min(minimum, balance);
      maximum = std::max(maximum, balance);
      ProcessSample(false, 0.48f, true);
    }
    if (mode == 0) {
      CHECK(minimum == 0.0f && maximum == 0.0f);
    } else {
      CHECK(maximum - minimum > 0.01f);
    }
  }
  InitProcessor();
  float minimum = 10.0f;
  float maximum = -10.0f;
  for (int i = 0; i < 24000; ++i) {
    ProcessSample(false, 0.9f, false);
    for (int j = 0; j < Player().NUM_GRAINS; ++j) {
      DelayGrain& grain = Player().grain_[j];
      if (!grain.done()) {
        float balance = grain.gain_[0][0] - grain.gain_[1][1];
        minimum = std::min(minimum, balance);
        maximum = std::max(maximum, balance);
      }
    }
  }
  CHECK(maximum - minimum > 0.01f);
}

void TestPitchCvImmediate() {
  test_checker.Start("TestPitchCvImmediate");
  Settings settings;
  for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
    settings.mutable_persistent_data()->adc_calibration[i].scale = 120.0f;
    settings.mutable_persistent_data()->adc_calibration[i].offset = -60.0f;
  }
  CvReader reader;
  reader.Init(&settings);
  for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
    reader.cv_.values_[i] = 32768;
  }
  reader.Read();
  CHECK(reader.cv(CV_ADC_CHANNEL_PITCH) == 0.0f);
  reader.cv_.values_[CV_ADC_CHANNEL_PITCH] = 39322;
  reader.Read();
  const float expected = 120.0f * (39322.0f / 65536.0f) - 60.0f;
  CHECK(reader.cv(CV_ADC_CHANNEL_PITCH) == expected);
  InitProcessor();
  parameters.pitch.has_cv = true;
  parameters.pitch.attenuverter = 1.0f;
  parameters.pitch.cv = reader.cv(CV_ADC_CHANNEL_PITCH);
  ProcessSample(true, 0.48f, true);
  // The replay increment is quantized to 1/1024 sample.
  CHECK(abs(Player().grain_[0].speed_ - 2048) <= 1);
  reader.cv_.values_[CV_ADC_CHANNEL_PITCH] = 32768;
  reader.Read();
  CHECK(reader.cv(CV_ADC_CHANNEL_PITCH) == 0.0f);
}

void TestCvChannelIsolation() {
  test_checker.Start("TestCvChannelIsolation");
  Settings settings;
  for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
    settings.mutable_persistent_data()->adc_calibration[i].scale = 2.0f;
    settings.mutable_persistent_data()->adc_calibration[i].offset = -1.0f;
  }
  const CvAdcChannel channels[] = {
    CV_ADC_CHANNEL_TIME, CV_ADC_CHANNEL_SIZE,
    CV_ADC_CHANNEL_SHAPE, CV_ADC_CHANNEL_PITCH
  };
  for (int changed = 0; changed < 4; ++changed) {
    CvReader reader;
    reader.Init(&settings);
    for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
      reader.cv_.values_[i] = 32768;
    }
    reader.Read();
    reader.cv_.values_[channels[changed]] = 49152;
    reader.Read();
    for (int i = 0; i < 4; ++i) {
      const float expected = i == changed
          ? (channels[i] == CV_ADC_CHANNEL_PITCH ? 0.5f : 0.25f)
          : 0.0f;
      CHECK(reader.cv(channels[i]) == expected);
    }
  }
}

void ProcessQuantizedBlock(bool trigger) {
  bool freeze[4];
  stmlib::GateFlags gates[4];
  FloatFrame in[4];
  FloatFrame out[4];
  for (int i = 0; i < 4; ++i) {
    freeze[i] = true;
    gates[i] = trigger && i == 0
        ? stmlib::GateFlags(stmlib::GATE_FLAG_RISING | stmlib::GATE_FLAG_HIGH)
        : stmlib::GATE_FLAG_LOW;
    in[i].l = 0.0f;
    in[i].r = 0.0f;
  }
  ModulatedParameter density;
  density.base = 0.48f;
  density.cv = 0.0f;
  Processor::MixParameters mix;
  mix.feedback = 0.0f;
  mix.dry_wet = 1.0f;
  mix.reverb_amount = 0.0f;
  mix.output_gate = false;
  processor.Process(SEED_BUTTON_STATE_OFF, gates, freeze, density,
      parameters, mix, in, out, 4);
}

void TestQuantizedGrainPitch() {
  test_checker.Start("TestQuantizedGrainPitch");
  for (int quality = 0; quality < 4; ++quality) {
    for (int mono = 0; mono < 2; ++mono) {
      for (int reverse = 0; reverse < 2; ++reverse) {
        InitProcessor();
        processor.Configure(Processor::Media(quality), mono);
        parameters.size.base = reverse ? 0.2f : 0.8f;
        parameters.pitch.base = 1.4f;
        parameters.pitch.cv = 3.0f;
        parameters.pitch.has_cv = true;
        parameters.pitch.attenuverter = 1.0f;
        processor.set_pitch_scale(PITCH_SCALE_FIFTHS);
        ProcessQuantizedBlock(true);
        DelayGranularPlayer* player = quality == 0
            ? &processor.processor_dirty_tape_.granular_player_
            : quality == 1 ? &processor.processor_clean_tape_.granular_player_
            : quality == 2
                ? &processor.processor_vintage_digital_.granular_player_
            : &processor.processor_digital_.granular_player_;
        DelayGrain& grain = player->grain_[0];
        const int speed = grain.speed_;
        const int expected = int(stmlib::SemitonesToRatio(7.0f) * 1024.0f);
        CHECK(abs(abs(speed) - expected) <= 1);
        CHECK((speed < 0) == bool(reverse));
        processor.set_pitch_scale(PITCH_SCALE_CHROMATIC);
        for (int i = 0; i < 20; ++i) {
          ProcessQuantizedBlock(false);
          CHECK(grain.speed_ == speed);
        }
      }
    }
  }
}

// Random intervals reaches every quality's grains.
void TestRandomIntervalGrains() {
  test_checker.Start("TestRandomIntervalGrains");
  for (int quality = 0; quality < 4; ++quality) {
    int off_grid[2] = { 0, 0 };
    for (int intervals = 0; intervals < 2; ++intervals) {
      for (int i = 0; i < 30; ++i) {
        InitProcessor();
        processor.Configure(Processor::Media(quality), false);
        parameters.size.base = 0.8f;
        parameters.pitch.base = 0.0f;
        parameters.pitch.cv = 0.0f;
        parameters.pitch.has_cv = false;
        parameters.pitch.attenuverter = -1.0f;
        processor.set_random_intervals(intervals);
        ProcessQuantizedBlock(true);
        DelayGranularPlayer* player = quality == 0
            ? &processor.processor_dirty_tape_.granular_player_
            : quality == 1 ? &processor.processor_clean_tape_.granular_player_
            : quality == 2
                ? &processor.processor_vintage_digital_.granular_player_
            : &processor.processor_digital_.granular_player_;
        const float offset = 12.0f * log2f(
            float(abs(player->grain_[0].speed_)) / 1024.0f);
        // One step of the grain's 1/1024 speed is under 0.02 semitone.
        off_grid[intervals] +=
            fabsf(offset - QuantizePitch(offset, PITCH_SCALE_FIFTHS)) > 0.02f;
      }
    }
    CHECK(off_grid[0] > 10 && off_grid[1] == 0);
  }
}

// Recent notes reaches every quality's grains, at the remembered notes.
void TestRecentNoteGrains() {
  test_checker.Start("TestRecentNoteGrains");
  const float notes[3] = { -5.0f, 0.0f, 7.0f };
  uint32_t now = 0;
  for (int n = 0; n < 3; ++n) {
    for (int i = 0; i < 11; ++i) {
      RememberNote(RANDOM_INTERVALS_RECENT_NOTES, true, notes[n], 1.0f, ++now);
    }
  }
  for (int quality = 0; quality < 4; ++quality) {
    int seen[3] = { 0, 0, 0 };
    for (int i = 0; i < 30; ++i) {
      InitProcessor();
      processor.Configure(Processor::Media(quality), false);
      parameters.size.base = 0.8f;
      parameters.pitch.base = 0.0f;
      parameters.pitch.cv = 3.0f;
      parameters.pitch.has_cv = true;
      parameters.pitch.attenuverter = -1.0f;
      processor.set_random_intervals(true);
      stmlib::Random::Seed(1 + i * 7919);
      ProcessQuantizedBlock(true);
      DelayGranularPlayer* player = quality == 0
          ? &processor.processor_dirty_tape_.granular_player_
          : quality == 1 ? &processor.processor_clean_tape_.granular_player_
          : quality == 2
              ? &processor.processor_vintage_digital_.granular_player_
          : &processor.processor_digital_.granular_player_;
      const float offset = 12.0f * log2f(
          float(abs(player->grain_[0].speed_)) / 1024.0f);
      int found = -1;
      for (int n = 0; n < 3; ++n) {
        found = fabsf(offset - notes[n]) < 0.03f ? n : found;
      }
      CHECK(found >= 0);
      seen[found >= 0 ? found : 0] += found >= 0;
    }
    CHECK(seen[0] && seen[1] && seen[2]);
  }
  RememberNote(RANDOM_INTERVALS_OFF, false, 0.0f, 0.0f, ++now);
}

void TestStereoWidth() {
  test_checker.Start("TestStereoWidth");
  CHECK(ModulatedStereoWidth(0, 1.0f) == 0.0f);
  CHECK(ModulatedStereoWidth(1, -1.0f) == 0.0f);
  CHECK(ModulatedStereoWidth(255, 1.0f) == 1.0f);
  CHECK(ModulatedStereoWidth(128, 0.25f) == 0.75f);
  for (int i = -200; i <= 200; ++i) {
    float amount = 0.5f + float(i) / 100.0f;
    CONSTRAIN(amount, 0.0f, 1.0f);
    CHECK(fabsf(ModulatedStereoWidth(128, float(i) / 100.0f)
        - amount) < 1e-5f);
  }
  DelayGranularPlayer player;
  player.Init(48000.0f);
  Parameters p;
  memset(&p, 0, sizeof(p));
  TriggerGenerator::Output trigger;
  memset(&trigger, 0, sizeof(trigger));
  trigger.regularity = 1.0f;
  // At centre the stereo matrix is identity, mono has equal gains.
  TrimmedLine line;
  line.length = 10000;
  line.freeze = false;
  DelayGrain grain;
  grain.Init(48000.0f);
  grain.Start(&line, 5000.0f, 1.0f, 100.0f, 0.5f, 1.0f, 0.5f, 0.0f);
  CHECK(grain.gain_[0][0] == 1.0f);
  CHECK(grain.gain_[1][1] == 1.0f);
  CHECK(grain.gain_[0][1] == 0.0f);
  CHECK(grain.gain_[1][0] == 0.0f);
  struct MonoLine : TrimmedLine { enum { NUM_CHANNELS = 1 }; };
  MonoLine mono;
  mono.length = 10000;
  mono.freeze = false;
  DelayGrain mono_grain;
  mono_grain.Init(48000.0f);
  mono_grain.Start(&mono, 5000.0f, 1.0f, 100.0f,
      0.5f, 1.0f, 0.5f, 0.0f);
  CHECK(mono_grain.gain_[0][0] == mono_grain.gain_[1][0]);
  float amplitude, stock, centred, wide;
  for (int i = 1; i <= 1000; ++i) {
    p.time.attenuverter = float(i % 100) / 100.0f;
    player.set_stereo_width(0.0f, false);
    stmlib::Random::Seed(i);
    player.ComputeGrainAmplitudeAndPan(trigger, p, &amplitude, &stock);
    const uint32_t after = stmlib::Random::GetWord();
    stmlib::Random::Seed(i);
    const float expected = BoundedRandomFloat(
        0.5f * player.ComputeSpread(trigger, p));
    CHECK(stock == expected);
    CHECK(stmlib::Random::GetWord() == after);
    player.set_stereo_width(0.0f, true);
    stmlib::Random::Seed(i);
    player.ComputeGrainAmplitudeAndPan(trigger, p, &amplitude, &centred);
    CHECK(centred == 0.5f);
    CHECK(stmlib::Random::GetWord() == after);
    player.set_stereo_width(1.0f, true);
    stmlib::Random::Seed(i);
    const float full_pan = stmlib::Random::GetFloat();
    stmlib::Random::Seed(i);
    player.ComputeGrainAmplitudeAndPan(trigger, p, &amplitude, &wide);
    CHECK(fabsf(wide - full_pan) < 1e-7f);
    CHECK(stmlib::Random::GetWord() == after);
    p.time.attenuverter = 0.0f;
    stmlib::Random::Seed(i);
    player.ComputeGrainAmplitudeAndPan(trigger, p, &amplitude, &wide);
    CHECK(fabsf(wide - full_pan) < 1e-7f);
  }
  DelayGrain* active = player.new_grain();
  active->Init(48000.0f);
  active->Start(&line, 5000.0f, 1.0f, 100.0f,
      0.5f, 1.0f, 0.2f, 0.0f);
  float gains[2][2];
  memcpy(gains, active->gain_, sizeof(gains));
  player.set_stereo_width(0.0f, true);
  player.ComputeGrainAmplitudeAndPan(trigger, p, &amplitude, &wide);
  CHECK(memcmp(gains, active->gain_, sizeof(gains)) == 0);
  player.set_stereo_width(1.0f, true);
  player.ComputeGrainAmplitudeAndPan(trigger, p, &amplitude, &wide);
  CHECK(memcmp(gains, active->gain_, sizeof(gains)) == 0);
}

void TestRenderedWidthLatch() {
  test_checker.Start("TestRenderedWidthLatch");
  DelayGranularPlayer changed, reference;
  changed.Init(48000.0f);
  reference.Init(48000.0f);
  changed.set_stereo_width(0.0f, true);
  reference.set_stereo_width(0.0f, true);
  TaggedLine line;
  Parameters p = { };
  p.time.base = p.size.base = 0.5f;
  TriggerGenerator::Output trigger = { };
  trigger.regularity = 1.0f;
  bool audible = false;
  for (int i = 0; i < 200; ++i) {
    trigger.trigger = i == 0 || i == 100;
    if (i == 1) {
      changed.set_stereo_width(1.0f, true);
    }
    FloatFrame a;
    a.l = 0.0f;
    a.r = 0.0f;
    FloatFrame b = a;
    stmlib::Random::Seed(123);
    changed.Render(&line, trigger, p, &a);
    stmlib::Random::Seed(123);
    reference.Render(&line, trigger, p, &b);
    if (i < 100) {
      CHECK(a.l == b.l && a.r == b.r);
    }
    if (i > 110 && (a.l != b.l || a.r != b.r)) {
      audible = true;
    }
  }
  CHECK(audible);
}

// Width fixed at byte 1 centres every grain, however random the patch: equal
// inputs give equal outputs. Stock (0) and byte 2 are the failing controls.
void TestCentredGrains() {
  test_checker.Start("TestCentredGrains");
  for (int width = 0; width <= 2; ++width) {
    DelayGranularPlayer player;
    player.Init(48000.0f);
    player.set_stereo_width(ModulatedStereoWidth(width, 0.0f), width != 0);
    TaggedLine line;
    Parameters p = { };
    p.time.base = p.size.base = 0.5f;
    p.time.attenuverter = p.size.attenuverter = 1.0f;
    p.shape.attenuverter = p.pitch.attenuverter = 1.0f;
    TriggerGenerator::Output trigger = { };
    stmlib::Random::Seed(414);
    bool audible = false;
    bool centred = true;
    for (int i = 0; i < 48000; ++i) {
      trigger.trigger = i % 2400 == 0;
      FloatFrame out;
      out.l = out.r = 0.0f;
      player.Render(&line, trigger, p, &out);
      audible = audible || out.l != 0.0f;
      centred = centred && out.l == out.r;
    }
    CHECK(audible);
    CHECK(centred == (width == 1));
  }
}

// 2026 rotates the list below 25 ms; 2024 resorts it from 5 ms (#237).
void TestGrainStealing() {
  test_checker.Start("TestGrainStealing");
  const int rates[] = { 24000, 32000, 48000 };
  for (int legacy = 0; legacy < 2; ++legacy) {
    for (int rate = 0; rate < 3; ++rate) {
      const int instant = rates[rate] / 200;
      const int simple = rates[rate] / 40;
      const int preemptive = rates[rate] / 10;
      const int intervals[] = {
        instant - 1, instant, instant + 1,
        simple - 1, simple, simple + 1, preemptive + 1
      };
      for (int test = 0; test < 7; ++test) {
        DelayGranularPlayer player;
        player.Init(float(rates[rate]));
        player.set_legacy_stealing(true);
        player.set_legacy_stealing(legacy);
        const int threshold = legacy ? instant : simple;
        CHECK(player.simple_scheduler_threshold_ == threshold);
        for (int i = 0; i < 32; ++i) {
          player.grain_[i].remaining_samples_ = 100000 + 31 - i;
        }
        const int interval = intervals[test];
        const bool rotate = interval < threshold;
        int fade[] = { instant, instant, interval, preemptive };
        if (rotate) {
          fade[0] = interval + 1;
          fade[2] = instant;
          if (interval > instant) {
            std::swap(fade[0], fade[2]);
          }
        } else if (interval > preemptive) {
          std::swap(fade[2], fade[3]);
        }
        player.grain_interval_ = interval;
        player.SortGrainList(false);
        for (int i = 0; i < 4; ++i) {
          const int index = rotate ? i + 1 : 31 - i;
          CHECK(player.grain_priority_list_[i] == &player.grain_[index]);
          CHECK(player.grain_priority_list_[i]->remaining_samples() == fade[i]);
        }
        CHECK(player.grain_interval_ == 0);
      }
    }
  }
}

// Rendered grains: the choices differ only between 5 and 25 ms intervals.
int CountStealingDifferences(int min_interval, int max_interval) {
  DelayGranularPlayer stock, legacy;
  stock.Init(48000.0f);
  legacy.Init(48000.0f);
  legacy.set_legacy_stealing(true);
  TaggedLine line;
  Parameters p = { };
  p.time.base = 0.5f;
  p.size.base = 0.85f;
  TriggerGenerator::Output trigger = { };
  trigger.regularity = 1.0f;
  uint32_t lcg = 1;
  int next = 0;
  int differences = 0;
  float peak = 0.0f;
  for (int i = 0; i < 48000; ++i) {
    trigger.trigger = i == next;
    if (trigger.trigger) {
      lcg = lcg * 1664525 + 1013904223;
      next += min_interval +
          int((lcg >> 8) % uint32_t(max_interval - min_interval + 1));
    }
    FloatFrame a;
    a.l = 0.0f;
    a.r = 0.0f;
    FloatFrame b = a;
    stmlib::Random::Seed(i);
    stock.Render(&line, trigger, p, &a);
    stmlib::Random::Seed(i);
    legacy.Render(&line, trigger, p, &b);
    differences += a.l != b.l || a.r != b.r;
    peak = std::max(peak, fabsf(a.l));
  }
  CHECK(peak > 0.01f);
  return differences;
}

void TestRenderedGrainStealing() {
  test_checker.Start("TestRenderedGrainStealing");
  CHECK(CountStealingDifferences(48, 230) == 0);
  CHECK(CountStealingDifferences(1210, 2400) == 0);
  CHECK(CountStealingDifferences(250, 1190) > 0);
}

// Hours without a grain: the next one steals as after a ten-second pause.
void LongPauseGrains(
    int interval, int elapsed, bool send, bool mono, int* remaining) {
  InitProcessor();
  processor.set_send_mix(send);
  parameters.monophonic_mode = mono;
  for (int i = 0; i < 32; ++i) {
    ProcessSample(true, 0.48f, true);
    ProcessSample(false, 0.48f, true);
  }
  Player().grain_interval_ = interval;
  // The firmware limits the interval before each block.
  for (int i = 0; i < 64; ++i) {
    processor.LimitGrainInterval();
    ProcessSample(false, 0.48f, true);
  }
  processor.LimitGrainInterval();
  CHECK(Player().grain_interval_ == elapsed);
  // Every grain still playing, so each fade the new grain sets shows.
  int before[32];
  for (int i = 0; i < 32; ++i) {
    Player().grain_[i].remaining_samples_ = 100000 + i;
    before[i] = Player().grain_[i].remaining_samples();
  }
  ProcessSample(true, 0.48f, true);
  // The new grain steals one and fades at least two more.
  int faded = 0;
  for (int i = 0; i < 32; ++i) {
    remaining[i] = Player().grain_[i].remaining_samples();
    faded += remaining[i] != before[i] - 1;
  }
  CHECK(faded >= 3);
}

void TestLongGrainPause() {
  test_checker.Start("TestLongGrainPause");
  for (int send = 0; send < 2; ++send) {
    for (int mono = 0; mono < 2; ++mono) {
      int paused[32];
      int overflowed[32];
      LongPauseGrains(480000, 480064, send, mono, paused);
      LongPauseGrains(
          INT_MAX - 32, kMaxGrainInterval, send, mono, overflowed);
      for (int i = 0; i < 32; ++i) {
        CHECK(overflowed[i] >= 0);
        CHECK(overflowed[i] == paused[i]);
      }
    }
  }
}

int main() {
  TestGrainStealing();
  TestLongGrainPause();
  TestRenderedGrainStealing();
  TestRenderedWidthLatch();
  TestStereoWidth();
  TestCentredGrains();
  TestMonophonicGrains();
  TestProcessorGrainLatch();
  TestQuantizedGrainPitch();
  TestRandomIntervalGrains();
  TestRecentNoteGrains();
  TestProcessorEnvelopeCompletion();
  TestProcessorVoiceRelease();
  TestProcessorVoiceSaturation();
  TestProcessorRandomPan();
  TestPitchCvImmediate();
  TestCvChannelIsolation();
  TestTrimGrainBounds();
  TestUntrimmedGrainRender();
  TestPlayingGrainSurvivesTrim();
  TestGrainTimeAndDirection();
  TestGrainDuration();
  TestGrainShape();
  TestPitchNotches();
  TestSmoothPitchLaw();
  TestPatchedAndNoon();
  TestPatchedRandomDepth();
  TestInternalDistributions();
  TestAttenurandomizerLaw();
  TestSharedRandomStream();
  return test_checker.failures() ? 1 : 0;
}
