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
// Control extremes, poisoned outputs, warm reset and pitches past the ratio
// table under ASan/UBSan, and the resonators stay bounded under retuning.

#include <cmath>
#include <cstdio>
#include <cstring>

#include "stmlib/utils/random.h"

#define private public
#include "beads/blob/models/shakers_engine.h"
#undef private
#include "beads/dsp/pitch_quantizer.h"
#include "beads/test/test_checker.h"

// Notes whose distance from the reference leaves the pitch ratio table
// (the sanitizer checks the index).
void TestPitchOutsideTable() {
  test_checker.Start("TestPitchOutsideTable");
  // A one-degree scale with a 128-semitone period takes PITCH at -78 down
  // to -128.
  beads::PitchScaleDefinition scale = { };
  scale.id = beads::PITCH_SCALE_FIFTHS;
  scale.size = 1;
  scale.period = 128.0f;
  beads::ConfigurePitchScales(&scale, 1, true);
  const float low = beads::QuantizePitch(-78.0f, beads::PITCH_SCALE_FIFTHS);
  CHECK(low == -128.0f);
  // From Plaits' root note of 48; 192 is the highest a scale reaches.
  const float notes[] = { 48.0f + low, 192.0f };
  plaits::Shakers engine;
  stmlib::BufferAllocator allocator(NULL, 0);
  engine.Init(&allocator);
  engine.Reset();
  plaits::EngineParameters parameters;
  memset(&parameters, 0, sizeof(parameters));
  parameters.trigger = plaits::TRIGGER_RISING_EDGE;
  float out[24];
  float aux[24];
  bool already_enveloped = false;
  for (int i = 0; i < 2; ++i) {
    parameters.note = notes[i];
    engine.Render(parameters, out, aux, 24, &already_enveloped);
    for (size_t j = 0; j < 24; ++j) {
      CHECK(std::isfinite(out[j]) && std::isfinite(aux[j]));
    }
  }
}

// The voices of every instrument for 2 s, struck every hold blocks at
// alternating notes (hold 0: one note, struck each second; sine: the pitch
// follows a 1999 Hz sine sampled per block, struck each second). Returns how
// many of the 96 let a resonator's state pass 100. A fixed note peaks near 12,
// at note 0; the output is clipped, so only the state shows growth.
int CountRunaways(int hold, float low, float high, bool sine, bool damped) {
  static plaits::Shakers engine;
  int runaways = 0;
  for (int instrument = 0; instrument < plaits::kShakersNumInstruments;
       ++instrument) {
    for (int v = 0; v < 6; ++v) {
      stmlib::BufferAllocator allocator(NULL, 0);
      engine.Init(&allocator);
      stmlib::Random::Seed(0x21 + v);
      plaits::EngineParameters parameters;
      memset(&parameters, 0, sizeof(parameters));
      parameters.harmonics = (instrument + 0.5f) /
          plaits::kShakersNumInstruments;
      parameters.timbre = v & 1 ? 1.0f : 0.5f;
      parameters.morph = v & 2 ? 1.0f : 0.5f;
      float out[12];
      float aux[12];
      bool already_enveloped = false;
      bool bounded = true;
      for (int block = 0; block < 8000; ++block) {
        parameters.note = hold && ((block / hold) & 1) ? high : low;
        if (sine) {
          parameters.note = low + (high - low) * (0.5f + 0.5f * sinf(
              6.2831853f * 1999.0f * 12.0f * float(block) / 48000.0f));
        }
        parameters.trigger = block % (hold > 1 ? hold : 4000) == 0
            ? plaits::TRIGGER_RISING_EDGE : plaits::TRIGGER_UNPATCHED;
        engine.Render(parameters, out, aux, 12, &already_enveloped);
        for (int k = 0; k < plaits::kShakersMaxResonances; ++k) {
          if (!damped) {
            engine.radius_[k] = 1.0f;
          }
          // False for NaN too.
          bounded = bounded && fabsf(engine.y1_[k]) < 100.0f;
        }
      }
      runaways += !bounded;
    }
  }
  return runaways;
}

// A ringing voice given new notes, or a new pitch every block, stays bounded.
void TestRetuneBounded() {
  test_checker.Start("TestRetuneBounded");
  // The bound does see a resonator that grows.
  CHECK(CountRunaways(0, 48.0f, 48.0f, false, false) > 0);
  CHECK(CountRunaways(0, 0.0f, 0.0f, false, true) == 0);
  const float notes[][2] = { { 48, 60 }, { 60, 84 }, { 0, 96 } };
  // hold 1 is a new pitch every block with the trigger repeating each second.
  const int holds[] = { 1, 6, 12, 48, 400 };
  for (int r = 0; r < 3; ++r) {
    for (int h = 0; h < 5; ++h) {
      CHECK(CountRunaways(
          holds[h], notes[r][0], notes[r][1], false, true) == 0);
    }
    CHECK(CountRunaways(0, notes[r][0], notes[r][1], true, true) == 0);
  }
}

int main() {
  TestPitchOutsideTable();
  TestRetuneBounded();
  plaits::Shakers engine;
  stmlib::BufferAllocator allocator(NULL, 0);
  engine.Init(&allocator);
  plaits::EngineParameters parameters;
  memset(&parameters, 0, sizeof(parameters));
  float out[24];
  float aux[24];
  bool already_enveloped = false;
  for (int note = -24; note <= 156; note += 12) {
    parameters.note = note;
    for (int control = 0; control < 8; ++control) {
      parameters.harmonics = control & 1 ? 1.0f : 0.0f;
      parameters.timbre = control & 2 ? 1.0f : 0.0f;
      parameters.morph = control & 4 ? 1.0f : 0.0f;
      engine.Reset();
      stmlib::Random::Seed(0x21);
      for (int block = 0; block < 256; ++block) {
        if (block >= 128) {
          parameters.harmonics = (block - 128) / 127.0f;
        }
        parameters.trigger = block % 7 == 0
            ? plaits::TRIGGER_RISING_EDGE : plaits::TRIGGER_UNPATCHED;
        memset(out, 0xff, sizeof(out));
        memset(aux, 0xff, sizeof(aux));
        engine.Render(parameters, out, aux, 24, &already_enveloped);
        for (size_t i = 0; i < 24; ++i) {
          if (!std::isfinite(out[i]) || !std::isfinite(aux[i])) {
            printf("ERROR: Shakers: non-finite output\n");
            return 1;
          }
        }
        if (block == 127) {
          engine.Reset();
        }
      }
    }
  }
  printf("Shakers: control extremes and warm reset OK\n");
  return test_checker.failures() ? 1 : 0;
}
