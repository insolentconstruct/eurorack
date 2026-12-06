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
// Oliverb at 24 and 48 kHz against its native 32 kHz behaviour, and FREEZE.

#include <cmath>
#include <cstdio>
#include <cstring>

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

// Below -100 dBFS, or falling by 2 dB or more over 20 s.
bool Sustains(const double* power) {
  const double late = Mean(power, 55, 65);
  return late > 1e-10 && late > 0.63 * Mean(power, 35, 45);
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

// pre_delay, size, pitch, decay, texture, diffusion, mod_rate, depth, mix
const Oliverb::Controls kShimmer = {
  0.018f, 0.5f, 24.0f, 1.0f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f };
const Oliverb::Controls kWideShimmer = {
  0.018f, 1.0f, 24.0f, 1.0f, 0.5f, 1.0f, 1.0f, 1.0f, 1.0f };
const Oliverb::Controls kHeldRoom = {
  0.018f, 0.5f, 0.0f, 1.0f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f };
const Oliverb::Controls kSmallShimmer = {
  0.018f, 0.0f, 24.0f, 0.95f, 0.75f, 0.5f, 0.0f, 0.0f, 1.0f };
const Oliverb::Controls kLargeShimmer = {
  0.018f, 1.0f, 24.0f, 0.95f, 0.75f, 0.5f, 0.0f, 0.0f, 1.0f };
const Oliverb::Controls kBrightRoom = {
  0.018f, 1.0f, 0.0f, 0.95f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f };

// Native Parasites lets these die away; the old rate scaling held them.
void TestShimmerDecays() {
  test_checker.Start("TestShimmerDecays");
  double power[kSeconds];
  Render(24000, kShimmer, false, power);
  CHECK(!Sustains(power));
  Render(24000, kSmallShimmer, false, power);
  CHECK(!Sustains(power));
  Render(48000, kWideShimmer, false, power);
  CHECK(!Sustains(power));
  Render(48000, kLargeShimmer, false, power);
  CHECK(!Sustains(power));
}

// Native Parasites holds this one at maximum DECAY; so does every rate.
void TestHeldRoomSustains() {
  test_checker.Start("TestHeldRoomSustains");
  for (size_t r = 0; r < sizeof(kRates) / sizeof(kRates[0]); ++r) {
    double power[kSeconds];
    Render(kRates[r], kHeldRoom, false, power);
    CHECK(Sustains(power));
  }
  // Barely above unity gain natively: needs the damping filters' peak gain.
  double power[kSeconds];
  Render(24000, kBrightRoom, false, power);
  CHECK(Sustains(power));
}

// 32 kHz is native: levels and decay times from before the change.
void TestNativeRateUnchanged() {
  test_checker.Start("TestNativeRateUnchanged");
  const Oliverb::Controls room = {
    0.018f, 1.0f, 0.0f, 0.6f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f };
  double power[kSeconds];
  Render(32000, room, false, power);
  CHECK(fabs(10.0 * log10(power[6]) + 29.7575) < 0.05);
  CHECK(fabs(10.0 * log10(power[8]) + 49.0448) < 0.05);
  Render(32000, kWideShimmer, false, power);
  CHECK(fabsf(DecayTime(power, 1e-4) - 24.0f) <= 1.0f);
  CHECK(fabsf(DecayTime(power, 1e-6) - 30.0f) <= 1.0f);
}

// The output sample for sample: a hash of 2 s through every path.
uint32_t OutputHash(int rate) {
  reverb.Init(buffer, rate);
  const int size = rate / 4000;
  const Oliverb::Controls c = {
    0.05f, 0.8f, 0.5f, 0.9f, 0.7f, 1.0f, 1.0f, 1.0f, 0.8f };
  uint32_t hash = 2166136261U;
  for (int block = 0; block < 8000; ++block) {
    FloatFrame in[12];
    FloatFrame out[12];
    bool freeze[12];
    for (int i = 0; i < size; ++i) {
      in[i].l = float((block * size + i) * 73 % 2048 - 1024) / 8192.0f;
      in[i].r = float((block * size + i) * 137 % 2048 - 1024) / 8192.0f;
      freeze[i] = block >= 6000 && block < 7000;
    }
    reverb.Process(c, freeze, in, out, size);
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(out);
    for (size_t i = 0; i < size * sizeof(out[0]); ++i) {
      hash = (hash ^ bytes[i]) * 16777619U;
    }
  }
  return hash;
}

void TestFreezeHolds() {
  test_checker.Start("TestFreezeHolds");
  const Oliverb::Controls c = {
    0.018f, 1.0f, 0.0f, 1.0f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f };
  for (size_t r = 0; r < sizeof(kRates) / sizeof(kRates[0]); ++r) {
    double power[kSeconds];
    Render(kRates[r], c, true, power);
    // The loop gain stays at one; only interpolation slowly dulls the hold.
    CHECK(power[kSeconds - 1] > 0.01 * power[kDrive + 1]);
  }
}

void TestOutputHashes() {
  test_checker.Start("TestOutputHashes");
  // 32 kHz is the hash from before the 24 and 48 kHz changes.
  const uint32_t hashes[] = { 0x3b9df3f4U, 0xec0c289fU, 0xf46460b4U };
  for (size_t r = 0; r < sizeof(kRates) / sizeof(kRates[0]); ++r) {
    const uint32_t hash = OutputHash(kRates[r]);
    CHECK(hash == hashes[r]);
  }
}

int main() {
  TestShimmerDecays();
  TestHeldRoomSustains();
  TestNativeRateUnchanged();
  TestFreezeHolds();
  TestOutputHashes();
  return test_checker.failures() ? 1 : 0;
}
