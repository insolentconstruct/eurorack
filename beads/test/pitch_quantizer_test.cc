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
// Fixed-root pitch grids and randomized pitch sampling.

#include <algorithm>
#include <cmath>

#include "beads/dsp/randomized_parameter.h"
#include "beads/test/test_checker.h"

using namespace beads;

void TestPitchGrids() {
  test_checker.Start("TestPitchGrids");
  CHECK(QuantizePitch(-0.5f, PITCH_SCALE_CHROMATIC) == -1.0f);
  CHECK(QuantizePitch(3.5f, PITCH_SCALE_FIFTHS) == 0.0f);
  CHECK(QuantizePitch(9.5f, PITCH_SCALE_FIFTHS) == 7.0f);
  CHECK(QuantizePitch(2.0f, PITCH_SCALE_MAJOR) == 2.0004f);
  CHECK(QuantizePitch(8.0f, PITCH_SCALE_MINOR) == 8.0004f);
  const float pentatonics[2][5] = {
    { 0.0f, 2.0004f, 3.9996f, 6.9996f, 9.0f },
    { 0.0f, 3.0f, 5.0004f, 6.9996f, 9.9996f }
  };
  for (int s = 0; s < 2; ++s) {
    const PitchScale scale = PitchScale(PITCH_SCALE_PENTATONIC_MAJOR + s);
    CHECK(kPitchScales[scale - 1].size == 5);
    for (int i = 0; i < 5; ++i) {
      const float lower = pentatonics[s][i];
      const float upper = i == 4 ? 12.0f : pentatonics[s][i + 1];
      const float midpoint = 0.5f * (lower + upper);
      CHECK(QuantizePitch(lower, scale) == lower);
      CHECK(QuantizePitch(midpoint - 0.0001f, scale) == lower);
      CHECK(QuantizePitch(midpoint, scale) == lower);
      CHECK(QuantizePitch(midpoint + 0.0001f, scale) == upper);
    }
  }
  CHECK(fabsf(QuantizePitch(1.6f, PITCH_SCALE_PELOG) - 1.53f) < 0.00001f);
  CHECK(fabsf(QuantizePitch(-4.0f, PITCH_SCALE_BHAIRAV) + 4.0788f)
      < 0.00001f);
  CHECK(fabsf(QuantizePitch(3.0f, PITCH_SCALE_SHRI) - 3.156f) < 0.00001f);
  for (int s = 1; s < PITCH_SCALE_LAST; ++s) {
    const PitchScale scale = PitchScale(s);
    float previous = -1000.0f;
    for (int i = -12000; i <= 12000; ++i) {
      const float pitch = float(i) * 0.01f;
      const float q = QuantizePitch(pitch, scale);
      CHECK(q >= previous);
      CHECK(fabsf(QuantizePitch(q, scale) - q) < 0.00002f);
      // Away from decision boundaries, translating an octave translates output.
      if (fabsf(pitch - q) < 0.1f) {
        CHECK(fabsf(QuantizePitch(pitch + 12.0f, scale) - q - 12.0f)
            < 0.00002f);
      }
      CHECK(QuantizePitch(pitch, PITCH_SCALE_OFF) == pitch);
      previous = q;
    }
    const PitchScaleNotes& notes = kPitchScales[s - 1];
    for (int i = 0; i < notes.size; ++i) {
      const float degree = kPitchScaleNotes[notes.offset + i];
      CHECK(QuantizePitch(degree, scale) == degree);
      if (scale >= PITCH_SCALE_FIFTHS) {
        const float upper = i + 1 == notes.size ? 12.0f
            : kPitchScaleNotes[notes.offset + i + 1];
        for (int octave = -8; octave <= 8; ++octave) {
          const float lower_pitch = float(octave * 12) + degree;
          const float upper_pitch = float(octave * 12) + upper;
          const float midpoint = 0.5f * (lower_pitch + upper_pitch);
          CHECK(QuantizePitch(midpoint, scale) == lower_pitch);
          CHECK(QuantizePitch(midpoint + 0.0001f, scale) == upper_pitch);
        }
      }
    }
  }
}

void TestRandomizedPitchGrid() {
  test_checker.Start("TestRandomizedPitchGrid");
  RandomizedParameter p;
  p.base = -3.7f;
  p.cv = 12.0f;
  for (int cv = 0; cv < 2; ++cv) {
    p.has_cv = cv;
    for (int a = -1; a <= 1; ++a) {
      p.attenuverter = float(a) * 0.7f;
      for (int i = 1; i < 100; ++i) {
        stmlib::Random::Seed(i);
        const float pitch = p.value(NULL, 0, 24.0f, false);
        const uint32_t next = stmlib::Random::GetWord();
        stmlib::Random::Seed(i);
        CHECK(p.pitch_value(PITCH_SCALE_PELOG, false) ==
            stmlib::SemitonesToRatio(QuantizePitch(pitch, PITCH_SCALE_PELOG)));
        CHECK(stmlib::Random::GetWord() == next);
        stmlib::Random::Seed(i);
        const float stock = p.pitch_value();
        stmlib::Random::Seed(i);
        CHECK(p.pitch_value(PITCH_SCALE_OFF, false) == stock);
        if (a >= 0) {
          // Random intervals only acts counter-clockwise.
          stmlib::Random::Seed(i);
          CHECK(p.pitch_value(PITCH_SCALE_OFF, true) == stock);
        }
        // Exactly: the offset snaps, then the scale; same random draws.
        for (int c = 0; c < 3; ++c) {
          p.cv = c == 0 ? 12.0f : c == 1 ? 0.0f : -5.0f;
          stmlib::Random::Seed(i);
          const float raw = p.value(NULL, 0, 24.0f, false);
          const uint32_t after = stmlib::Random::GetWord();
          const float snapped = a < 0
              ? p.base + QuantizePitch(raw - p.base, PITCH_SCALE_FIFTHS)
              : raw;
          stmlib::Random::Seed(i);
          CHECK(p.pitch_value(PITCH_SCALE_PELOG, true) ==
              stmlib::SemitonesToRatio(
                  QuantizePitch(snapped, PITCH_SCALE_PELOG)));
          CHECK(stmlib::Random::GetWord() == after);
        }
        p.cv = 12.0f;
      }
    }
  }
}

// CCW random pitch uses fifths/octaves, then scale quantization (#8).
// CW stays continuous.
void TestRandomIntervals() {
  test_checker.Start("TestRandomIntervals");
  RandomizedParameter p;
  p.base = 2.5f;
  p.cv = 0.0f;
  p.has_cv = false;
  int off_grid[2] = { 0, 0 };
  int moved = 0;
  for (int side = 0; side < 2; ++side) {
    p.attenuverter = side ? 0.8f : -0.8f;
    for (int i = 0; i < 2000; ++i) {
      const float offset = 12.0f * log2f(
          p.pitch_value(PITCH_SCALE_OFF, true)) - p.base;
      const float snapped = QuantizePitch(offset, PITCH_SCALE_FIFTHS);
      off_grid[side] += fabsf(offset - snapped) > 0.001f;
      moved += !side && fabsf(offset) > 0.5f;
    }
  }
  printf("Random intervals: CCW moved %d, off the grid CCW %d CW %d\n",
      moved, off_grid[0], off_grid[1]);
  CHECK(moved > 200);
  CHECK(off_grid[0] == 0 && off_grid[1] > 1900);
  // With a scale, the result is on the scale.
  p.attenuverter = -0.8f;
  for (int i = 0; i < 500; ++i) {
    const float pitch = 12.0f * log2f(p.pitch_value(PITCH_SCALE_MAJOR, true));
    CHECK(fabsf(pitch - QuantizePitch(pitch, PITCH_SCALE_MAJOR)) < 0.001f);
  }
}

void TestCustomIntervalInteractions() {
  test_checker.Start("TestCustomIntervalInteractions");
  PitchScaleDefinition custom = { };
  custom.id = 15;
  custom.size = 3;
  custom.period = 13.0f;
  custom.notes[1] = 3.25f;
  custom.notes[2] = 8.125f;
  ConfigurePitchScales(&custom, 1, true);
  int changed[2] = { 0, 0 };
  for (int patched = 0; patched < 2; ++patched) {
    RandomizedParameter p;
    p.base = 2.5f;
    p.cv = 12.0f;
    p.has_cv = patched;
    for (int side = 0; side < 2; ++side) {
      p.attenuverter = side ? 0.8f : -0.8f;
      for (int i = 0; i < 256; ++i) {
        float ratio[2];
        for (int intervals = 0; intervals < 2; ++intervals) {
          stmlib::Random::Seed(0x81273849U + uint32_t(i) * 997);
          ratio[intervals] = p.pitch_value(PitchScale(15), intervals);
          const float pitch = 12.0f * log2f(ratio[intervals]);
          float phase = fmodf(pitch, custom.period);
          if (phase < 0.0f) {
            phase += custom.period;
          }
          bool on_scale = phase < 0.002f ||
              custom.period - phase < 0.002f;
          for (int note = 1; note < custom.size; ++note) {
            on_scale |= fabsf(phase - custom.notes[note]) < 0.002f;
          }
          CHECK(on_scale);
        }
        if (side) {
          CHECK(ratio[0] == ratio[1]);
        } else {
          changed[patched] += ratio[0] != ratio[1];
        }
      }
    }
    CHECK(changed[patched] > 0);
  }
  ConfigurePitchScales(NULL, 0, false);
}

void TestCustomPitchGrids() {
  test_checker.Start("TestCustomPitchGrids");
  PitchScaleDefinition bank[kMaxCustomScales] = { };
  for (size_t i = 0; i < kMaxCustomScales; ++i) {
    bank[i].id = 2 + i;
    bank[i].period = 13.0f;
    bank[i].size = 1 + i;
    for (size_t j = 0; j < bank[i].size; ++j) {
      bank[i].notes[j] = float(j) * 13.0f / float(bank[i].size);
    }
  }
  bank[0].size = 24;
  for (size_t j = 0; j < bank[0].size; ++j) {
    bank[0].notes[j] = float(j) * 13.0f / float(bank[0].size);
  }
  ConfigurePitchScales(bank, kMaxCustomScales, true);
  for (size_t s = 0; s < kMaxCustomScales; ++s) {
    const PitchScale scale = PitchScale(bank[s].id);
    float previous = -1000.0f;
    for (int i = -12000; i < 12000; ++i) {
      const float pitch = float(i) * 0.01f;
      const float q = QuantizePitch(pitch, scale);
      CHECK(q >= previous);
      CHECK(fabsf(QuantizePitch(q, scale) - q) < 0.0001f);
      CHECK(fabsf(QuantizePitch(pitch + 13.0f, scale) - q - 13.0f)
          < 0.0001f || fabsf(pitch - q) > 0.25f);
      previous = q;
    }
    for (size_t i = 0; i < bank[s].size; ++i) {
      CHECK(QuantizePitch(bank[s].notes[i], scale) == bank[s].notes[i]);
    }
  }
  // The caller may discard or edit its decoded profile after installation.
  bank[0].notes[1] = 0.01f;
  CHECK(QuantizePitch(0.5f, PITCH_SCALE_FIFTHS) > 0.5f);
  CHECK(QuantizePitch(3.5f, PITCH_SCALE_CHROMATIC) == 3.0f);
  CHECK(QuantizeFifths(3.5f) == 0.0f);
  CHECK(QuantizeFifths(9.5f) == 7.0f);
  RandomizedParameter random;
  random.base = 2.5f;
  random.cv = 0.0f;
  random.has_cv = false;
  random.attenuverter = -0.8f;
  for (int i = 0; i < 128; ++i) {
    const float offset = 12.0f * log2f(
        random.pitch_value(PITCH_SCALE_OFF, true)) - random.base;
    CHECK(fabsf(offset - QuantizeFifths(offset)) < 0.001f);
  }
  CHECK(QuantizePitch(2.345f, PITCH_SCALE_OFF) == 2.345f);
  ConfigurePitchScales(NULL, 0, true);
  CHECK(QuantizePitch(2.345f, PitchScale(15)) == 2.345f);
  ConfigurePitchScales(NULL, 0, false);
  CHECK(QuantizePitch(2.0f, PITCH_SCALE_MAJOR) == 2.0004f);
}

void TestCustomPitchRatioLimits() {
  test_checker.Start("TestCustomPitchRatioLimits");
  for (int period = 0; period < 2; ++period) {
    for (int side = 0; side < 2; ++side) {
      PitchScaleDefinition bank[kMaxCustomScales] = { };
      for (size_t i = 0; i < kMaxCustomScales; ++i) {
        bank[i].id = i + 2;
        bank[i].period = period ? 128.0f : 78.0f;
        bank[i].size = period ? 1 : 2;
        bank[i].notes[1] = period ? 0.0f : side ? 24.0f : 54.0f;
        bank[i].name[0] = 'R';
      }
      ConfigurePitchScales(bank, kMaxCustomScales, true);
      RandomizedParameter p;
      // Synth::Render adds the clamped +/-60 CV to the +/-24 knob, then
      // clears has_cv. Its attenuverter can add another +/-24 of randomness.
      p.base = side ? -24.0f - 60.0f : 24.0f + 60.0f;
      p.has_cv = false;
      p.cv = 0.0f;
      p.attenuverter = 0.9999f;
      int outside = 0;
      for (size_t id = 2; id <= kMaxPitchScaleId; ++id) {
        for (int i = 0; i < 256; ++i) {
          const uint32_t seed = 0x12345678 + uint32_t(i) * 997;
          stmlib::Random::Seed(seed);
          const float raw = p.value(NULL, 0, 24.0f, false);
          const float q = QuantizePitch(raw, PitchScale(id));
          outside += q < -120.0f || q > 120.0f;
          CHECK(fabsf(raw) <= 108.0f);
          CHECK(fabsf(q) <= 144.0f);
          stmlib::Random::Seed(seed);
          const float ratio = p.pitch_value(PitchScale(id), false);
          const float reference = powf(2.0f, q / 12.0f);
          CHECK(ratio > 0.0f && ratio <= 4096.0f);
          CHECK(fabsf(ratio / reference - 1.0f) < 0.001f);
          CHECK(ratio == stmlib::SemitonesToRatioSafe(q));
        }
      }
      CHECK(outside > 0);
      const float off = stmlib::SemitonesToRatio(p.base);
      p.has_cv = true;
      p.attenuverter = 0.0f;
      CHECK(p.pitch_value(PITCH_SCALE_OFF, false) == off);
    }
  }
  ConfigurePitchScales(NULL, 0, false);
  // Keep the factory path bit-identical over every reachable synth input.
  RandomizedParameter p;
  p.cv = 0.0f;
  p.has_cv = true;
  p.attenuverter = 0.0f;
  for (int scale = PITCH_SCALE_OFF; scale < PITCH_SCALE_LAST; ++scale) {
    for (int i = -10800; i <= 10800; i += 11) {
      p.base = float(i) * 0.01f;
      const float expected = stmlib::SemitonesToRatio(
          QuantizePitch(p.base, PitchScale(scale)));
      CHECK(p.pitch_value(PitchScale(scale), false) == expected);
    }
  }
}

// Scale degrees around a pitch, from the stateless quantizer.
static void Neighbours(float pitch, PitchScale scale, float* below,
    float* note, float* above) {
  *note = QuantizePitch(pitch, scale);
  *below = *note;
  *above = *note;
  for (float p = *note; *below == *note; p -= 0.01f) {
    *below = QuantizePitch(p, scale);
  }
  for (float p = *note; *above == *note; p += 0.01f) {
    *above = QuantizePitch(p, scale);
  }
}

// CV noise at a decision point holds the note; a note changes 1/16 of a step
// past the midpoint, as in Braids, and a fresh quantizer matches (#441).
static void CheckHysteresis(PitchScale scale, float from, float to) {
  PitchQuantizer quantizer;
  quantizer.Init();
  for (float pitch = from; pitch < to; pitch += 0.0937f) {
    PitchQuantizer fresh;
    fresh.Init();
    CHECK(fresh.Process(pitch, scale) == QuantizePitch(pitch, scale));
    float below, note, above;
    Neighbours(pitch, scale, &below, &note, &above);
    const float upper_midpoint = 0.5f * (note + above);
    // A wobble of 1/20 of the step across the midpoint.
    const float wobble = 0.05f * (above - note);
    const float first = quantizer.Process(upper_midpoint - wobble, scale);
    bool stateless_moves = false;
    for (int i = 0; i < 64; ++i) {
      const float cv = upper_midpoint + (i & 1 ? wobble : -wobble);
      CHECK(quantizer.Process(cv, scale) == first);
      stateless_moves |= QuantizePitch(cv, scale) != first;
    }
    CHECK(stateless_moves);
    // Past 1/16 of the step the next note plays, and back the same way.
    const float margin = 0.07f * (above - note);
    CHECK(quantizer.Process(upper_midpoint + margin, scale) == above);
    CHECK(quantizer.Process(upper_midpoint - wobble, scale) == above);
    CHECK(quantizer.Process(upper_midpoint - margin, scale) == note);
    // A newly published scale, even one never played, forgets the note.
    quantizer.Process(upper_midpoint - wobble, scale);
    ForgetQuantizedNotes();
    CHECK(quantizer.Process(upper_midpoint + wobble, scale) == above);
    (void)below;
  }
  // A change of scale requantizes at once.
  PitchQuantizer quantizer_2;
  quantizer_2.Init();
  quantizer_2.Process(5.6f, scale);
  CHECK(quantizer_2.Process(5.6f, PITCH_SCALE_CHROMATIC) == 6.0f);
}

void TestPitchHysteresis() {
  test_checker.Start("TestPitchHysteresis");
  for (int scale = PITCH_SCALE_CHROMATIC; scale < PITCH_SCALE_LAST; ++scale) {
    CheckHysteresis(PitchScale(scale), -30.0f, 30.0f);
  }
  // A custom scale with its own period.
  PitchScaleDefinition custom[1] = { };
  custom[0].id = PITCH_SCALE_MAJOR;
  custom[0].period = 13.0f;
  custom[0].size = 3;
  custom[0].notes[1] = 4.0f;
  custom[0].notes[2] = 9.0f;
  ConfigurePitchScales(custom, 1, true);
  CheckHysteresis(PITCH_SCALE_MAJOR, -30.0f, 30.0f);
  ConfigurePitchScales(NULL, 0, false);
}

// Recent notes: a note counts once the CV has held for 10 ms, longer after a
// glide; counter-clockwise steps then land on the newest 1 to 8 notes (#220).
static uint32_t now;

static void Hold(float cv, int milliseconds, float amount) {
  while (milliseconds--) {
    RememberNote(RANDOM_INTERVALS_RECENT_NOTES, true, cv, amount, ++now);
  }
}

// Repeatable CV noise, uniform within +/- amplitude.
static uint32_t noise_state = 1;

static float Noise(float amplitude) {
  noise_state = noise_state * 1664525 + 1013904223;
  return amplitude * (float(noise_state >> 8) / 8388608.0f - 1.0f);
}

// One reading per millisecond, newest note only; true while it stays the note.
static bool Keeps(float cv, float note) {
  Hold(cv, 1, 0.0f);
  return RandomStep(0.0f) == note;
}

void TestRecentNotes() {
  test_checker.Start("TestRecentNotes");
  RememberNote(RANDOM_INTERVALS_RECENT_NOTES, true, 0.0f, 1.0f, now);
  CHECK(RandomStep(4.5f) == 4.5f);
  // A slewed or noisy CV is not a note until it settles.
  for (int i = 0; i < 40; ++i) {
    Hold(0.2f * float(i), 1, 1.0f);
  }
  CHECK(RandomStep(7.0f) == 7.0f);
  for (int i = 0; i < 9; ++i) {
    Hold(i & 1 ? 2.03f : 1.97f, 1, 1.0f);
  }
  CHECK(RandomStep(7.0f) == 7.0f);
  Hold(2.0f, 2, 1.0f);
  CHECK(RandomStep(7.0f) == 2.0f);
  // A melody, then a quarter-tone wobble that is not a new note.
  const float melody[] = { 0.0f, 4.0f, 7.0f, 11.0f, 14.0f, 14.3f };
  for (int n = 0; n < 6; ++n) {
    Hold(melody[n], 20, 1.0f);
  }
  // Just counter-clockwise of noon: only the newest note.
  Hold(14.3f, 1, 0.01f);
  for (int i = 0; i < 200; ++i) {
    CHECK(RandomStep(-9.0f) == 14.0f);
  }
  // Fully counter-clockwise: every remembered note, and only those.
  Hold(14.3f, 1, 1.0f);
  const float stored[6] = { 2.0f, 0.0f, 4.0f, 7.0f, 11.0f, 14.0f };
  int seen[6] = { 0, 0, 0, 0, 0, 0 };
  for (int i = 0; i < 3000; ++i) {
    const float note = RandomStep(-9.0f);
    int found = -1;
    for (int n = 0; n < 6; ++n) {
      found = note == stored[n] ? n : found;
    }
    CHECK(found >= 0);
    seen[found >= 0 ? found : 0] += found >= 0;
  }
  for (int n = 0; n < 6; ++n) {
    CHECK(seen[n] > 400 && seen[n] < 600);
  }
  // Half way: the newest 1 + round(0.5 x 7) = 5 notes.
  Hold(14.3f, 1, 0.5f);
  for (int i = 0; i < 2000; ++i) {
    CHECK(RandomStep(-9.0f) != 2.0f);
  }
  // Only the last eight are kept.
  for (int n = 0; n < 12; ++n) {
    Hold(float(n) * -1.0f - 20.0f, 11, 1.0f);
  }
  for (int i = 0; i < 2000; ++i) {
    const float note = RandomStep(0.0f);
    CHECK(note <= -24.0f && note >= -31.0f);
  }
  // The draw never reaches past the newest notes asked for.
  for (int count = 1; count <= 8; ++count) {
    Hold(-31.0f, 1, float(count - 1) / 7.0f);
    for (uint32_t seed = 0x26f5b720; seed < 0x26f5b720 + 64; ++seed) {
      stmlib::Random::Seed(seed);
      const float note = RandomStep(0.0f);
      CHECK(note <= -31.0f + float(count - 1) && note >= -31.0f);
    }
  }
  // A glide counts where it stops, not on the way (#243): 0.3 s over two
  // semitones, then a second over one.
  const float glide_from[2] = { -31.0f, -29.0f };
  const int glide_time[2] = { 300, 1000 };
  const int glide_hold[2] = { 50, 250 };
  for (int g = 0; g < 2; ++g) {
    const float to = glide_from[g] + float(2 - g);
    for (int i = 1; i <= glide_time[g]; ++i) {
      Hold(glide_from[g] + float(2 - g) * float(i) / float(glide_time[g]), 1,
          1.0f);
    }
    Hold(to, glide_hold[g], 0.0f);
    CHECK(RandomStep(0.0f) == to);
    Hold(to, 1, 1.0f / 7.0f);
    int seen_from = 0;
    for (int i = 0; i < 200; ++i) {
      const float note = RandomStep(0.0f);
      CHECK(note == to || note == glide_from[g]);
      seen_from += note == glide_from[g];
    }
    CHECK(seen_from > 50 && seen_from < 150);
  }
  // Switching away and back forgets the glide: a held CV counts in 10 ms.
  for (int i = 1; i <= 100; ++i) {
    Hold(-28.0f + 0.005f * float(i), 1, 1.0f);
  }
  RememberNote(RANDOM_INTERVALS_FIFTHS, true, -26.0f, 1.0f, ++now);
  Hold(-26.0f, 10, 0.0f);
  CHECK(RandomStep(0.0f) == -26.0f);
  // Slower glides, up with noise and then down, also count where they stop,
  // within 1.1 s; the next step still counts after 10 ms.
  const float slow_rates[5] = { 0.5f, 0.3f, 0.2f, 0.15f, 0.12f };
  float from = -26.0f;
  for (int r = 0; r < 5; ++r) {
    for (int down = 0; down < 2; ++down) {
      const float to = from + (down ? -1.0f : 1.0f);
      const float noise = down ? 0.0f : 0.015f;
      const float stored = RandomStep(0.0f);
      const int duration = int(1000.0f / slow_rates[r] + 0.5f);
      bool kept = true;
      for (int i = 1; i <= duration; ++i) {
        const float cv = from + (to - from) * float(i) / float(duration);
        kept = Keeps(cv + Noise(noise), stored) && kept;
      }
      CHECK(kept);
      for (int i = 0; i < 1100; ++i) {
        Hold(to + Noise(noise), 1, 0.0f);
      }
      CHECK(fabsf(RandomStep(0.0f) - to) <= noise);
      from = to;
    }
  }
  Hold(-23.0f, 10, 0.0f);
  CHECK(RandomStep(0.0f) == -26.0f);
  Hold(-23.0f, 1, 0.0f);
  CHECK(RandomStep(0.0f) == -23.0f);
  // An RC glide (0.5 s time constant) counts near its end, nowhere between.
  bool kept = true;
  for (int i = 1; i <= 4000; ++i) {
    const float cv = -21.0f - 2.0f * expf(-float(i) / 500.0f);
    Hold(cv, 1, 0.0f);
    const float note = RandomStep(0.0f);
    kept = (note == -23.0f || fabsf(note + 21.0f) < 0.1f) && kept;
  }
  CHECK(kept);
  CHECK(fabsf(RandomStep(0.0f) + 21.0f) < 0.1f);
  // Noise and a 5 Hz vibrato of a fifth of a semitone on a held note add no
  // notes, and the next step still counts after 10 ms.
  Hold(-18.0f, 11, 0.0f);
  kept = true;
  for (int i = 0; i < 3000; ++i) {
    const float vibrato = 0.2f * sinf(float(i) * 2.0f * float(M_PI) / 200.0f);
    kept = Keeps(-18.0f + vibrato + Noise(0.03f), -18.0f) && kept;
  }
  CHECK(kept);
  Hold(-18.0f, 1, 1.0f / 7.0f);
  for (int i = 0; i < 200; ++i) {
    const float note = RandomStep(0.0f);
    CHECK(note == -18.0f || fabsf(note + 21.0f) < 0.1f);
  }
  Hold(-17.5f, 10, 0.0f);
  CHECK(RandomStep(0.0f) == -18.0f);
  Hold(-17.5f, 1, 0.0f);
  CHECK(RandomStep(0.0f) == -17.5f);
  // Unplugged it is Free; unplugging forgets; the clock may wrap.
  RememberNote(RANDOM_INTERVALS_RECENT_NOTES, false, 3.0f, 1.0f, ++now);
  CHECK(RandomStep(3.5f) == 3.5f);
  now = 0xfffffffa;
  Hold(5.0f, 12, 1.0f);
  CHECK(RandomStep(0.0f) == 5.0f);

  // Grains: clockwise stays stock; counter-clockwise lands on base + note.
  RandomizedParameter p;
  p.base = -3.0f;
  p.cv = 9.0f;
  p.has_cv = true;
  for (int a = -1; a <= 1; ++a) {
    p.attenuverter = 0.6f * float(a);
    for (int i = 1; i < 200; ++i) {
      stmlib::Random::Seed(i);
      const float stock = p.pitch_value(PITCH_SCALE_OFF, false);
      stmlib::Random::Seed(i);
      const float recent = p.pitch_value(PITCH_SCALE_OFF, true);
      if (a >= 0) {
        CHECK(recent == stock);
      } else {
        CHECK(recent == stmlib::SemitonesToRatio(-3.0f + 5.0f));
      }
    }
  }
  // A scale still applies afterwards.
  p.attenuverter = -0.6f;
  CHECK(p.pitch_value(PITCH_SCALE_MAJOR, true) ==
      stmlib::SemitonesToRatio(QuantizePitch(2.0f, PITCH_SCALE_MAJOR)));
  // Free and Fifths and octaves give the steps back as before.
  RememberNote(RANDOM_INTERVALS_FIFTHS, true, 0.0f, 1.0f, ++now);
  CHECK(RandomStep(3.5f) == QuantizeFifths(3.5f));
  RememberNote(RANDOM_INTERVALS_OFF, true, 0.0f, 1.0f, ++now);
  CHECK(RandomStep(3.5f) == QuantizeFifths(3.5f));
}

// Glides as the bench plays them, with ADC-like noise at 4 readings per ms
// and slower glides down to 0.13 semitone per second: only notes count,
// nothing on the way (#243).
void TestRecentNotesNoisyGlides() {
  test_checker.Start("TestRecentNotesNoisyGlides");
  noise_state = 1;
  const float melody[16] = {
    3, 5, 2, 3, 5, 2, 3, 5, 7, 10, 9, 7, 10, 9, 7, 10
  };
  const float slews[4] = { 0.1f, 0.3f, 0.6f, 1.0f };
  for (int s = 0; s < 5; ++s) {
    RememberNote(RANDOM_INTERVALS_RECENT_NOTES, false, 0.0f, 1.0f, ++now);
    const int count = s < 4 ? 32 : 3;
    float from = s < 4 ? melody[0] : 0.0f;
    float previous_newest = NAN;
    bool only_notes = true;
    int notes = 0;
    for (int k = 0; k < count; ++k) {
      const float to = s < 4 ? melody[k % 16] : float(2 * (k & 1));
      const int glide = s < 4 ? int(slews[s] * 1000.0f) : 15000;
      const int hold = s < 4 ? 1250 - glide : 3000;
      for (int ms = 1; ms <= glide + hold; ++ms) {
        ++now;
        const float x = ms < glide
            ? from + (to - from) * float(ms) / float(glide) : to;
        for (int r = 0; r < 4; ++r) {
          // Sum of three uniforms: about 0.02 semitone RMS.
          const float noise = Noise(0.02f) + Noise(0.02f) + Noise(0.02f);
          RememberNote(RANDOM_INTERVALS_RECENT_NOTES, true, x + noise, 1.0f,
              now);
          const float newest = NewestNote(NAN);
          if (!std::isnan(newest) && newest != previous_newest) {
            previous_newest = newest;
            ++notes;
            bool on_note = fabsf(newest - from) < 0.1f ||
                fabsf(newest - to) < 0.1f;
            for (int n = 0; n < 16 && s < 4; ++n) {
              on_note = on_note || fabsf(newest - melody[n]) < 0.1f;
            }
            only_notes = only_notes && on_note;
          }
        }
      }
      from = to;
    }
    // At least 90% of the steps count, as the bench's slewed row requires.
    CHECK(only_notes);
    CHECK(10 * notes >= 9 * count);
  }
  // Two semitones in 14 s (0.143 per second) under 20 noise seeds.
  for (uint32_t seed = 150; seed < 170; ++seed) {
    noise_state = seed;
    RememberNote(RANDOM_INTERVALS_RECENT_NOTES, false, 0.0f, 1.0f, ++now);
    bool only_ends = true;
    for (int ms = 1; ms <= 17000; ++ms) {
      ++now;
      const float x = ms < 14000 ? 2.0f * float(ms) / 14000.0f : 2.0f;
      for (int r = 0; r < 4; ++r) {
        const float noise = Noise(0.02f) + Noise(0.02f) + Noise(0.02f);
        RememberNote(RANDOM_INTERVALS_RECENT_NOTES, true, x + noise, 1.0f,
            now);
        const float newest = NewestNote(NAN);
        only_ends = only_ends && (std::isnan(newest) ||
            fabsf(newest) < 0.1f || fabsf(newest - 2.0f) < 0.1f);
      }
    }
    CHECK(only_ends);
  }
}

int main() {
  TestPitchHysteresis();
  TestPitchGrids();
  TestCustomIntervalInteractions();
  TestCustomPitchGrids();
  TestCustomPitchRatioLimits();
  TestRandomizedPitchGrid();
  TestRandomIntervals();
  TestRecentNotes();
  TestRecentNotesNoisyGlides();
  return test_checker.failures() ? 1 : 0;
}
