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
// Oliverb at Parasites' 32 kHz: tails, self-oscillation and FREEZE.

#include <cmath>
#include <cstdio>
#include <cstring>

#include "beads/dsp/fx/oliverb.h"
#include "beads/test/test_checker.h"

using namespace beads;

const int kRate = kOliverbSampleRate;
const int kBlock = kRate / 4000;
const int kSeconds = 65;
const int kDrive = 5;

uint16_t buffer[32768];
Oliverb reverb;

// Five seconds of noise, then silence; mean power of each second.
void Render(const Oliverb::Controls& c, bool hold, double* power) {
  reverb.Init(buffer);
  uint32_t rng = 7;
  double energy = 0.0;
  for (int n = 0; n < kSeconds * kRate; n += kBlock) {
    FloatFrame in[kBlock];
    FloatFrame out[kBlock];
    bool freeze[kBlock];
    for (int i = 0; i < kBlock; ++i) {
      rng = 1664525u * rng + 1013904223u;
      const float x = n < kDrive * kRate
          ? (float(rng >> 8) / 8388608.0f - 1.0f) * 0.5f : 0.0f;
      in[i].l = in[i].r = x;
      freeze[i] = hold && n >= kDrive * kRate;
    }
    reverb.Process(c, freeze, in, out, kBlock);
    for (int i = 0; i < kBlock; ++i) {
      CHECK(std::isfinite(out[i].l) && std::isfinite(out[i].r));
      energy += 0.5 * (double(out[i].l) * out[i].l +
          double(out[i].r) * out[i].r);
    }
    if ((n + kBlock) % kRate == 0) {
      power[n / kRate] = energy / kRate;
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

// Above -100 dBFS and falling less than 2 dB over 20 s.
bool Sustains(const double* power) {
  const double late = Mean(power, 55, 65);
  return late > 1e-10 && late > 0.63 * Mean(power, 35, 45);
}

// pre_delay, size, pitch, decay, texture, diffusion, mod_rate, depth, mix
const Oliverb::Controls kShimmer = {
  0.018f, 0.5f, 24.0f, 1.0f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f };
const Oliverb::Controls kLargeShimmer = {
  0.018f, 1.0f, 24.0f, 1.0f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f };
const Oliverb::Controls kWideShimmer = {
  0.018f, 1.0f, 24.0f, 1.0f, 0.5f, 1.0f, 1.0f, 1.0f, 1.0f };
const Oliverb::Controls kHeldRoom = {
  0.018f, 0.5f, 0.0f, 1.0f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f };

// These held at 24 or 48 kHz; at Parasites' rate they die away.
void TestShimmerDecays() {
  test_checker.Start("TestShimmerDecays");
  const Oliverb::Controls* shimmers[] = {
    &kShimmer, &kLargeShimmer, &kWideShimmer
  };
  for (size_t i = 0; i < sizeof(shimmers) / sizeof(shimmers[0]); ++i) {
    double power[kSeconds];
    Render(*shimmers[i], false, power);
    CHECK(!Sustains(power));
  }
}

// Parasites self-oscillates here at maximum DECAY, and so does Oliverb.
void TestHeldRoomSustains() {
  test_checker.Start("TestHeldRoomSustains");
  double power[kSeconds];
  Render(kHeldRoom, false, power);
  CHECK(Sustains(power));
}

void TestFreezeHolds() {
  test_checker.Start("TestFreezeHolds");
  const Oliverb::Controls c = {
    0.018f, 1.0f, 0.0f, 1.0f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f };
  double power[kSeconds];
  Render(c, true, power);
  // The loop gain stays at one; only interpolation slowly dulls the hold.
  CHECK(power[kSeconds - 1] > 0.01 * power[kDrive + 1]);
}

// Two seconds through every path, sample for sample, as the 32 kHz path
// played before the other rates were removed.
void TestOutputHash() {
  test_checker.Start("TestOutputHash");
  reverb.Init(buffer);
  const Oliverb::Controls c = {
    0.05f, 0.8f, 0.5f, 0.9f, 0.7f, 1.0f, 1.0f, 1.0f, 0.8f };
  uint32_t hash = 2166136261U;
  for (int block = 0; block < 8000; ++block) {
    FloatFrame in[kBlock];
    FloatFrame out[kBlock];
    bool freeze[kBlock];
    for (int i = 0; i < kBlock; ++i) {
      in[i].l = float((block * kBlock + i) * 73 % 2048 - 1024) / 8192.0f;
      in[i].r = float((block * kBlock + i) * 137 % 2048 - 1024) / 8192.0f;
      freeze[i] = block >= 6000 && block < 7000;
    }
    reverb.Process(c, freeze, in, out, kBlock);
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(out);
    for (size_t i = 0; i < sizeof(out); ++i) {
      hash = (hash ^ bytes[i]) * 16777619U;
    }
  }
  CHECK(hash == 0xec0c289fU);
}

int main() {
  TestShimmerDecays();
  TestHeldRoomSustains();
  TestFreezeHolds();
  TestOutputHash();
  return test_checker.failures() ? 1 : 0;
}
