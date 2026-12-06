// Copyright 2026 Insolent Construct.
//
// Author: Insolent Construct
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
// Oliverb tails after the input stops, kept tails, input and FREEZE.

#include <algorithm>
#include <cmath>
#include <cstdio>

#define private public
#include "beads/dsp/fx/oliverb.h"
#undef private
#include "beads/test/test_checker.h"

using namespace beads;

const int kRates[] = { 24000, 32000, 48000 };
const int kSeconds = 65;
const int kDrive = 5;

enum Input {
  INPUT_BURST,  // Noise for the first five seconds, then silence.
  INPUT_QUIET,  // Noise at about -50 dBFS throughout.
  INPUT_CLICKS,  // A 1 ms click every second.
  INPUT_SPARSE,  // A 1 ms click every 20 s.
  INPUT_FAINT,  // Noise at about -75 dBFS throughout, below the threshold.
  INPUT_IMPULSE,  // The burst, then one 0.011 sample at 45 s.
  INPUT_PULSES  // The burst, then one FREEZE sample inside a block each 5 s.
};

uint16_t buffer[32768];
Oliverb reverb;
float trim_after_impulse;

// Mean output power of each second; the input level follows GainControl.
void Render(int rate, const Oliverb::Controls& controls, Input input,
    int freeze_from, int freeze_to, double* power) {
  reverb.Init(buffer, rate);
  Oliverb::Controls c = controls;
  c.input_level = 0.0f;
  const int block_size = rate / 4000;
  uint32_t rng = 7;
  double energy = 0.0;
  for (int n = 0; n < kSeconds * rate; n += block_size) {
    FloatFrame in[12];
    FloatFrame out[12];
    bool freeze[12];
    for (int i = 0; i < block_size; ++i) {
      rng = 1664525u * rng + 1013904223u;
      const float noise = float(rng >> 8) / 8388608.0f - 1.0f;
      float x = 0.0f;
      if (input == INPUT_QUIET) {
        x = noise * 0.0055f;
      } else if (input == INPUT_CLICKS) {
        x = (n + i) % rate < rate / 1000 ? 0.5f : 0.0f;
      } else if (input == INPUT_SPARSE) {
        x = (n + i) % (20 * rate) < rate / 1000 ? 0.5f : 0.0f;
      } else if (input == INPUT_FAINT) {
        x = noise * 0.0003f;
      } else if (n < kDrive * rate) {
        x = noise * 0.5f;
      } else if (input == INPUT_IMPULSE && n + i == 45 * rate) {
        x = 0.011f;
      }
      in[i].l = in[i].r = x;
      freeze[i] = n >= freeze_from * rate && n < freeze_to * rate;
      if (input == INPUT_PULSES && i == 2 && n % (5 * rate) == 0 &&
          n > kDrive * rate) {
        freeze[i] = true;
      }
      SLOPE(c.input_level, fabsf(x), 0.1f, 2.0f / rate);
    }
    c.frozen = false;
    for (int i = 0; i < block_size; ++i) {
      c.frozen = c.frozen || freeze[i];
    }
    reverb.Process(c, freeze, in, out, block_size);
    if (input == INPUT_IMPULSE && n == 45 * rate) {
      trim_after_impulse = reverb.trim_;
    }
    for (int i = 0; i < block_size; ++i) {
      CHECK(std::isfinite(out[i].l) && std::isfinite(out[i].r));
      energy += 0.5 * (double(out[i].l) * out[i].l +
          double(out[i].r) * out[i].r);
    }
    if ((n + block_size) % rate == 0) {
      power[n / rate] = energy / rate;
      energy = 0.0;
    }
  }
}

double Mean(const double* power, int start, int end) {
  double sum = 0.0;
  for (int i = start; i < end; ++i) {
    sum += power[i];
  }
  return sum / (end - start);
}

// Seconds after the input stops until the level falls by a ratio.
float DecayTime(const double* power, double ratio) {
  for (int i = kDrive; i < kSeconds; ++i) {
    if (power[i] < ratio * power[kDrive - 1]) {
      return float(i - kDrive);
    }
  }
  return float(kSeconds);
}

// Settings that once held a steady tail, one family per mechanism.
const Oliverb::Controls kSustained[] = {
  // pre_delay, size, pitch, decay, texture, diffusion, mod_rate, depth, mix
  { 0.018f, 0.5f, 24.0f, 1.0f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f },
  { 0.018f, 0.0f, 0.0f, 0.85f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f },
  { 0.018f, 1.0f, 24.0f, 1.0f, 0.5f, 1.0f, 1.0f, 1.0f, 1.0f },
};

void TestTailsDecay() {
  test_checker.Start("TestTailsDecay");
  for (size_t r = 0; r < sizeof(kRates) / sizeof(kRates[0]); ++r) {
    for (size_t s = 0; s < sizeof(kSustained) / sizeof(kSustained[0]); ++s) {
      double power[kSeconds];
      Render(kRates[r], kSustained[s], INPUT_BURST, 0, 0, power);
      const double middle = Mean(power, 35, 45);
      const double late = Mean(power, 55, 65);
      // Below -100 dBFS, or falling faster than 0.1 dB/s.
      if (!CHECK(late < 1e-10 || late < 0.63 * middle)) {
        printf("  %d Hz, setting %d: %.1f -> %.1f dBFS\n", kRates[r],
            int(s), 10.0 * log10(middle), 10.0 * log10(late));
      }
    }
  }
}

// Long tails that decay by themselves keep their length: 40 and 60 dB times
// before the fix.
void TestLongTailsKept() {
  test_checker.Start("TestLongTailsKept");
  const Oliverb::Controls room = {
    0.018f, 1.0f, 0.0f, 0.75f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f };
  const Oliverb::Controls shimmer = {
    0.018f, 1.0f, 24.0f, 1.0f, 0.5f, 1.0f, 1.0f, 1.0f, 1.0f };
  const float room_t40[] = { 24.0f, 23.0f, 24.0f };
  const float room_t60[] = { 33.0f, 31.0f, 33.0f };
  for (size_t r = 0; r < sizeof(kRates) / sizeof(kRates[0]); ++r) {
    double power[kSeconds];
    Render(kRates[r], room, INPUT_BURST, 0, 0, power);
    CHECK(fabsf(DecayTime(power, 1e-4) - room_t40[r]) <= 1.0f);
    CHECK(fabsf(DecayTime(power, 1e-6) - room_t60[r]) <= 1.0f);
  }
  double power[kSeconds];
  Render(32000, shimmer, INPUT_BURST, 0, 0, power);
  CHECK(fabsf(DecayTime(power, 1e-4) - 24.0f) <= 1.0f);
  CHECK(fabsf(DecayTime(power, 1e-6) - 30.0f) <= 1.0f);
}

// Below the bend the tail is unchanged: dBFS at 6-7 and 8-9 s before the fix.
void TestLowDecayUnchanged() {
  test_checker.Start("TestLowDecayUnchanged");
  const Oliverb::Controls c = {
    0.018f, 1.0f, 0.0f, 0.6f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f };
  const double expected[][2] = {
    { -29.3629, -47.7642 }, { -29.7575, -49.0448 }, { -30.4929, -49.4813 }
  };
  for (size_t r = 0; r < sizeof(kRates) / sizeof(kRates[0]); ++r) {
    double power[kSeconds];
    Render(kRates[r], c, INPUT_BURST, 0, 0, power);
    CHECK(fabs(10.0 * log10(power[6]) - expected[r][0]) < 0.05);
    CHECK(fabs(10.0 * log10(power[8]) - expected[r][1]) < 0.05);
  }
}

// With quiet or sparse input still present, a held tail keeps its level.
void TestInputKeepsGain() {
  test_checker.Start("TestInputKeepsGain");
  const Input inputs[] = { INPUT_QUIET, INPUT_CLICKS };
  for (size_t r = 0; r < sizeof(kRates) / sizeof(kRates[0]); ++r) {
    for (size_t i = 0; i < sizeof(inputs) / sizeof(inputs[0]); ++i) {
      double power[kSeconds];
      Render(kRates[r], kSustained[1], inputs[i], 0, 0, power);
      // The held level is about -4 dBFS; an eased loop would sit far lower.
      CHECK(Mean(power, 55, 65) > 0.1);
      CHECK(Mean(power, 55, 65) > 0.8 * Mean(power, 15, 25));
    }
  }
}

void TestFreezeHolds() {
  test_checker.Start("TestFreezeHolds");
  for (size_t r = 0; r < sizeof(kRates) / sizeof(kRates[0]); ++r) {
    double power[kSeconds];
    const Oliverb::Controls c = {
      0.018f, 1.0f, 0.0f, 1.0f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f };
    Render(kRates[r], c, INPUT_BURST, kDrive, kSeconds, power);
    // The loop gain stays at one; only interpolation slowly dulls the hold.
    CHECK(power[kSeconds - 1] > 0.01 * power[kDrive + 1]);
  }
}

// A tail released from FREEZE gets its loop gain back.
void TestFreezeRestoresGain() {
  test_checker.Start("TestFreezeRestoresGain");
  for (size_t r = 0; r < sizeof(kRates) / sizeof(kRates[0]); ++r) {
    double power[kSeconds];
    Render(kRates[r], kSustained[1], INPUT_BURST, 45, 50, power);
    // Back at the old loop gain the tail grows about 20 dB in a second.
    // Back at the old loop gain the tail grows about 20 dB in a second.
    CHECK(power[51] > 20.0 * power[49]);
  }
}

// Clicks 20 s apart keep the held level steady: no easing between them.
void TestSparseInputKeepsGain() {
  test_checker.Start("TestSparseInputKeepsGain");
  for (size_t r = 0; r < sizeof(kRates) / sizeof(kRates[0]); ++r) {
    double power[kSeconds];
    Render(kRates[r], kSustained[1], INPUT_SPARSE, 0, 0, power);
    double lowest = power[25];
    double highest = power[25];
    for (int t = 25; t < kSeconds; ++t) {
      lowest = std::min(lowest, power[t]);
      highest = std::max(highest, power[t]);
    }
    CHECK(lowest > 0.5 * highest);
  }
}

// Input below the threshold cannot hold the tank at its old -9 dBFS level.
void TestFaintInputEased() {
  test_checker.Start("TestFaintInputEased");
  for (size_t r = 0; r < sizeof(kRates) / sizeof(kRates[0]); ++r) {
    double power[kSeconds];
    Render(kRates[r], kSustained[1], INPUT_FAINT, 0, 0, power);
    // Held for the first 20 s as before; at 48 kHz it never builds up.
    CHECK(kRates[r] == 48000 || power[20] > 0.1);
    CHECK(Mean(power, 55, 65) < 1e-6);
  }
}

// One input sample gives the full loop gain back to an eased tail.
void TestImpulseRestoresGain() {
  test_checker.Start("TestImpulseRestoresGain");
  for (size_t r = 0; r < sizeof(kRates) / sizeof(kRates[0]); ++r) {
    double power[kSeconds];
    Render(kRates[r], kSustained[1], INPUT_IMPULSE, 0, 0, power);
    CHECK(power[44] < 0.5 * power[30]);
    CHECK(trim_after_impulse == 1.0f);
    CHECK(power[50] > 0.8 * power[30]);
  }
}

// The block that brings input back already plays at the full loop gain.
void TestRestoreBeforeRender() {
  test_checker.Start("TestRestoreBeforeRender");
  static uint16_t other_buffer[32768];
  static Oliverb other;
  reverb.Init(buffer, 32000);
  other.Init(other_buffer, 32000);
  Oliverb::Controls c = kSustained[1];
  c.input_level = 0.5f;
  c.frozen = false;
  bool freeze[8] = { };
  FloatFrame in[8];
  FloatFrame out[8];
  FloatFrame other_out[8];
  uint32_t rng = 7;
  for (int n = 0; n < 4000; ++n) {
    for (int i = 0; i < 8; ++i) {
      rng = 1664525u * rng + 1013904223u;
      in[i].l = in[i].r = (float(rng >> 8) / 8388608.0f - 1.0f) * 0.5f;
    }
    if (n == 3999) {
      reverb.trim_ = 0.75f;
    }
    reverb.Process(c, freeze, in, out, 8);
    other.Process(c, freeze, in, other_out, 8);
  }
  bool same = true;
  for (int i = 0; i < 8; ++i) {
    same = same && out[i].l == other_out[i].l && out[i].r == other_out[i].r;
  }
  CHECK(same);
}

// A FREEZE sample inside a block counts as FREEZE for the whole block.
void TestFreezePulses() {
  test_checker.Start("TestFreezePulses");
  for (size_t r = 0; r < sizeof(kRates) / sizeof(kRates[0]); ++r) {
    double power[kSeconds];
    Render(kRates[r], kSustained[1], INPUT_PULSES, 0, 0, power);
    CHECK(Mean(power, 55, 65) > 0.1);
  }
}

int main() {
  TestTailsDecay();
  TestLongTailsKept();
  TestLowDecayUnchanged();
  TestInputKeepsGain();
  TestFreezeHolds();
  TestFreezeRestoresGain();
  TestSparseInputKeepsGain();
  TestFaintInputEased();
  TestImpulseRestoresGain();
  TestFreezePulses();
  TestRestoreBeforeRender();
  return test_checker.failures() ? 1 : 0;
}
