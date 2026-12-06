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
// Oliverb tails after the input stops, kept tails and FREEZE.

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "beads/dsp/fx/oliverb.h"
#include "beads/test/test_checker.h"

using namespace beads;

const int kRates[] = { 24000, 32000, 48000 };
const int kSeconds = 65;
const int kDrive = 5;

uint16_t buffer[32768];
Oliverb reverb;

// Five seconds of noise, then silence; mean power of each second.
void Render(int rate, const Oliverb::Controls& c, bool hold, double* power) {
  reverb.Init(buffer, rate);
  const int block_size = rate / 4000;
  uint32_t rng = 7;
  double energy = 0.0;
  for (int n = 0; n < kSeconds * rate; n += block_size) {
    FloatFrame in[12];
    FloatFrame out[12];
    bool freeze[12];
    for (int i = 0; i < block_size; ++i) {
      rng = 1664525u * rng + 1013904223u;
      const float x = n < kDrive * rate
          ? (float(rng >> 8) / 8388608.0f - 1.0f) * 0.5f : 0.0f;
      in[i].l = in[i].r = x;
      freeze[i] = hold && n >= kDrive * rate;
    }
    reverb.Process(c, freeze, in, out, block_size);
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

// Seconds after the input stops until the level falls 40 dB.
float Decay40(const double* power) {
  for (int i = kDrive; i < kSeconds; ++i) {
    if (power[i] < 1e-4 * power[kDrive - 1]) {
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
      Render(kRates[r], kSustained[s], false, power);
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

void TestFreezeHolds() {
  test_checker.Start("TestFreezeHolds");
  for (size_t r = 0; r < sizeof(kRates) / sizeof(kRates[0]); ++r) {
    double power[kSeconds];
    const Oliverb::Controls c = {
      0.018f, 1.0f, 0.0f, 1.0f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f };
    Render(kRates[r], c, true, power);
    // The loop gain stays at one; only interpolation slowly dulls the hold.
    CHECK(power[kSeconds - 1] > 0.01 * power[kDrive + 1]);
  }
}

// A long tail at the bend: 23 to 24 s before it, 22 to 23 s with it.
void TestLongTailKept() {
  test_checker.Start("TestLongTailKept");
  const Oliverb::Controls c = {
    0.018f, 1.0f, 0.0f, 0.75f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f };
  float shortest = kSeconds;
  float longest = 0.0f;
  for (size_t r = 0; r < sizeof(kRates) / sizeof(kRates[0]); ++r) {
    double power[kSeconds];
    Render(kRates[r], c, false, power);
    const float t = Decay40(power);
    CHECK(t >= 20.0f && t <= 26.0f);
    shortest = std::min(shortest, t);
    longest = std::max(longest, t);
  }
  CHECK(longest - shortest <= 2.0f);
}

// Below the bend the tail is unchanged: dBFS at 6-7 and 8-9 s before the bend.
void TestLowDecayUnchanged() {
  test_checker.Start("TestLowDecayUnchanged");
  const Oliverb::Controls c = {
    0.018f, 1.0f, 0.0f, 0.6f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f };
  const double expected[][2] = {
    { -29.3629, -47.7642 }, { -29.7575, -49.0448 }, { -30.4929, -49.4813 }
  };
  for (size_t r = 0; r < sizeof(kRates) / sizeof(kRates[0]); ++r) {
    double power[kSeconds];
    Render(kRates[r], c, false, power);
    CHECK(fabs(10.0 * log10(power[6]) - expected[r][0]) < 0.05);
    CHECK(fabs(10.0 * log10(power[8]) - expected[r][1]) < 0.05);
  }
}

int main() {
  TestTailsDecay();
  TestLongTailKept();
  TestLowDecayUnchanged();
  TestFreezeHolds();
  return test_checker.failures() ? 1 : 0;
}
