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
// Abyss impulse response, gravity, freeze and rate checks.

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "stmlib/utils/random.h"

#include "beads/dsp/fx/abyss.h"
#include "beads/dsp/randomized_parameter.h"
#include "beads/test/test_checker.h"

using namespace beads;

const int kRates[] = { 48000, 32000, 24000 };
const int kBank0Floats = 512 * 1024 / sizeof(float);
const int kBank1Floats = 256 * 1024 / sizeof(float);

// Float-backed banks with canaries immediately outside each bank.
float storage_0[kBank0Floats + 2];
float storage_1[kBank1Floats + 2];
float* const bank_0 = storage_0 + 1;
float* const bank_1 = storage_1 + 1;

void InitAbyss(Abyss* abyss, int rate) {
  abyss->Init(reinterpret_cast<uint8_t*>(bank_0),
      reinterpret_cast<uint8_t*>(bank_1), float(rate));
}

bool SameFrame(const FloatFrame& a, const FloatFrame& b) {
  return a.l == b.l && a.r == b.r;
}

// Codec blocks are 6, 8 or 12 frames at 24, 32 or 48 kHz.
// Render accumulates one energy bucket per second of its ten-second scene.
struct Response {
  double energy[10];
  int first;
};

Response Render(int rate, const Abyss::Controls& c, bool hold) {
  Abyss abyss;
  memset(bank_0, 0xa5, kBank0Floats * sizeof(float));
  memset(bank_1, 0x5a, kBank1Floats * sizeof(float));
  InitAbyss(&abyss, rate);

  Response response = { { 0.0 }, -1 };
  const int block_size = rate / 4000;
  for (int n = 0; n < 10 * rate; n += block_size) {
    FloatFrame in[12];
    FloatFrame out[12];
    bool freeze[12];
    for (int i = 0; i < block_size; ++i) {
      in[i].l = n + i == rate / 4 ? 0.8f : 0.0f;
      in[i].r = 0.0f;
      freeze[i] = hold && n + i >= rate + 1;
    }
    abyss.Process(c, freeze, in, out, block_size);
    for (int i = 0; i < block_size; ++i) {
      const float l = out[i].l;
      const float r = out[i].r;
      CHECK(std::isfinite(l) && std::isfinite(r));
      CHECK(fabsf(l) < 2.0f && fabsf(r) < 2.0f);
      const double energy = double(l) * l + double(r) * r;
      const int t = n + i;
      if (response.first < 0 && t > rate / 4 && energy > 1e-9) {
        response.first = t;
      }
      response.energy[t / rate] += energy;
    }
  }
  return response;
}

void TestAbyss() {
  test_checker.Start("TestAbyss");
  for (size_t i = 0; i < sizeof(kRates) / sizeof(kRates[0]); ++i) {
    const int rate = kRates[i];
    Abyss::Controls c = { 0.8f, 0.85f, 0.7f, 0.65f, 0.5f, 0.0f, 0.5f, 1.0f };
    const Response normal = Render(rate, c, false);
    CHECK(fabsf(float(normal.first) / float(rate) - 0.378f) < 0.006f);
    CHECK(normal.energy[4] > 1e-5);
    CHECK(normal.energy[9] < normal.energy[4]);
    const Response frozen = Render(rate, c, true);
    CHECK(frozen.energy[9] > 0.65 * frozen.energy[3]);
    CHECK(frozen.energy[9] < 1.5 * frozen.energy[3]);
    CHECK(frozen.energy[9] > 10.0 * normal.energy[9]);
    c.gravity = 0.0f;
    const Response bloom = Render(rate, c, false);
    CHECK(bloom.energy[0] < 0.07 * normal.energy[0]);
    CHECK(fabs(bloom.energy[3] - normal.energy[3]) < 1e-6);
    c.gravity = 1.0f;
    const Response inverse = Render(rate, c, false);
    // Fully CW swells from 20 dB down, not from silence as CCW does.
    CHECK(inverse.energy[0] > bloom.energy[0]);
    CHECK(inverse.energy[1] > inverse.energy[0]);
    // The cut leaves the tail 20 dB down.
    CHECK(fabs(inverse.energy[4] / normal.energy[4] - 0.01) < 0.001);
    c.gravity = 0.5f;
    c.pitch = 0.6f;
    const Response shimmer = Render(rate, c, false);
    CHECK(shimmer.energy[2] != normal.energy[2]);
    c.pitch = -1.0f;
    c.room = 1.0f;
    c.drift = 1.0f;
    c.decay = 1.0f;
    const Response large = Render(rate, c, false);
    CHECK(large.first > normal.first);
    c.mix = 0.0f;
    const Response dry = Render(rate, c, false);
    CHECK(dry.first == -1 && dry.energy[0] > 0.6);
  }
}

// A sustained input, every control at maximum, must not mute fully CW.
double SustainedEnergy(int rate, float gravity) {
  Abyss abyss;
  InitAbyss(&abyss, rate);
  const Abyss::Controls c = {
    1.0f, 1.0f, 1.0f, 1.0f, gravity, 1.0f, 1.0f, 1.0f
  };
  const int block_size = rate / 4000;
  double energy = 0.0;
  for (int n = 0; n < 8 * rate; n += block_size) {
    FloatFrame in[12];
    FloatFrame out[12];
    bool freeze[12] = { };
    for (int i = 0; i < block_size; ++i) {
      in[i].l = in[i].r = (n + i) / (rate / 1000) & 1 ? -0.5f : 0.5f;
    }
    abyss.Process(c, freeze, in, out, block_size);
    for (int i = 0; i < block_size; ++i) {
      if (n >= 7 * rate) {
        energy += double(out[i].l) * out[i].l;
      }
    }
  }
  return energy / rate;
}

void TestAbyssSustained() {
  test_checker.Start("TestAbyssSustained");
  for (size_t i = 0; i < sizeof(kRates) / sizeof(kRates[0]); ++i) {
    const double noon = SustainedEnergy(kRates[i], 0.5f);
    const double clockwise = SustainedEnergy(kRates[i], 1.0f);
    CHECK(noon > 1e-4);
    CHECK(fabs(clockwise / noon - 0.01) < 0.001);
  }
}

void TestRightImpulse(int rate) {
  test_checker.Start("TestRightImpulse");
  Abyss abyss;
  InitAbyss(&abyss, rate);
  const Abyss::Controls c = { 1.0f, 0.8f, 0.0f, 0.0f, 0.5f, 0.0f, 0.5f, 1.0f };
  const int block_size = rate / 4000;
  int first_left = -1;
  int first_right = -1;
  for (int n = 0; n < rate; n += block_size) {
    FloatFrame in[12] = { };
    FloatFrame out[12];
    bool freeze[12] = { };
    in[0].r = n == 0 ? 0.8f : 0.0f;
    abyss.Process(c, freeze, in, out, block_size);
    for (int i = 0; i < block_size; ++i) {
      if (first_left < 0 && fabsf(out[i].l) > 1e-6f) {
        first_left = n + i;
      }
      if (first_right < 0 && fabsf(out[i].r) > 1e-6f) {
        first_right = n + i;
      }
    }
  }
  CHECK(abs(first_right - int(0.181f * rate)) <= 1);
  CHECK(first_left > first_right);
}

void TestDry(int rate) {
  test_checker.Start("TestDry");
  Abyss abyss;
  InitAbyss(&abyss, rate);
  const Abyss::Controls c = { 0.7f, 0.8f, 0.9f, 0.8f, 0.9f, 1.0f, 0.5f, 0.0f };
  const int block_size = rate / 4000;
  bool identical = true;
  for (int n = 0; n < rate; n += block_size) {
    FloatFrame in[12];
    FloatFrame out[12];
    bool freeze[12];
    for (int i = 0; i < block_size; ++i) {
      in[i].l = ((n + i) % 33 - 16) * 0.03125f;
      in[i].r = ((n + i) % 19 - 9) * 0.0625f;
      freeze[i] = n + i >= rate / 2 + 1;
    }
    abyss.Process(c, freeze, in, out, block_size);
    for (int i = 0; i < block_size; ++i) {
      identical &= SameFrame(in[i], out[i]);
    }
  }
  CHECK(identical);
}

void TestResetAndBanks(int rate) {
  Abyss abyss;
  const float canary = 123.25f;
  storage_0[0] = bank_0[kBank0Floats] = canary;
  storage_1[0] = bank_1[kBank1Floats] = canary;
  // Both histories must fit with 4 KiB to spare in each bank.
  const int end_0 = kBank0Floats - 4096 / sizeof(float);
  const int end_1 = kBank1Floats - 4096 / sizeof(float);
  bank_0[end_0] = bank_0[kBank0Floats - 1] = canary;
  bank_1[end_1] = bank_1[kBank1Floats - 1] = canary;

  const int samples = 2 * rate;
  const int block_size = rate / 4000;
  std::vector<FloatFrame> first(samples);
  bool identical = true;
  for (int pass = 0; pass < 2; ++pass) {
    InitAbyss(&abyss, rate);
    for (int n = 0; n < samples; n += block_size) {
      FloatFrame in[12] = { };
      FloatFrame out[12];
      bool freeze[12];
      in[0].l = n == 0 ? 0.8f : 0.0f;
      in[0].r = n == 0 ? -0.6f : 0.0f;
      for (int i = 0; i < block_size; ++i) {
        freeze[i] = n + i >= rate + 1;
      }
      const Abyss::Controls c = {
        1.0f, 1.0f, 1.0f, 0.8f, 0.8f, 1.0f, 0.3f, 1.0f
      };
      abyss.Process(c, freeze, in, out, block_size);
      for (int i = 0; i < block_size; ++i) {
        if (pass == 0) {
          first[n + i] = out[i];
        } else {
          identical &= SameFrame(first[n + i], out[i]);
        }
      }
    }
  }
  test_checker.Start("TestReset");
  CHECK(identical);
  test_checker.Start("TestBankBoundaries");
  CHECK(storage_0[0] == canary && bank_0[kBank0Floats] == canary);
  CHECK(storage_1[0] == canary && bank_1[kBank1Floats] == canary);
  CHECK(bank_0[end_0] == canary && bank_0[kBank0Floats - 1] == canary);
  CHECK(bank_1[end_1] == canary && bank_1[kBank1Floats - 1] == canary);
}

void RenderFreezeEdges(int rate, bool split, bool release,
    std::vector<FloatFrame>* output) {
  Abyss abyss;
  InitAbyss(&abyss, rate);
  const int block_size = rate / 4000;
  for (int n = 0; n < 4 * rate; n += block_size) {
    FloatFrame in[12] = { };
    FloatFrame* out = &(*output)[n];
    bool freeze[12];
    in[0].l = n == 0 || n == 2 * rate ? 0.8f : 0.0f;
    in[0].r = n == 0 || n == 2 * rate ? -0.6f : 0.0f;
    for (int i = 0; i < block_size; ++i) {
      freeze[i] = n + i >= rate + 1 && (!release || n + i < 2 * rate + 1);
    }
    Abyss::Controls c = { 0.8f, 0.85f, 0.0f, 0.65f, 0.5f, 0.0f, 0.5f, 1.0f };
    if (!split && n >= 5 * rate / 4 && n < 7 * rate / 4) {
      c.room = 1.0f;
      c.decay = 0.1f;
      c.tone = 0.0f;
    }
    if (split && freeze[0] != freeze[1]) {
      abyss.Process(c, freeze, in, out, 1);
      abyss.Process(c, freeze + 1, in + 1, out + 1, block_size - 1);
    } else {
      abyss.Process(c, freeze, in, out, block_size);
    }
  }
}

void TestFreezeEdges(int rate) {
  test_checker.Start("TestFreezeEdges");
  std::vector<FloatFrame> edges(4 * rate);
  std::vector<FloatFrame> split(4 * rate);
  std::vector<FloatFrame> hold(4 * rate);
  RenderFreezeEdges(rate, false, true, &edges);
  RenderFreezeEdges(rate, true, true, &split);
  RenderFreezeEdges(rate, false, false, &hold);

  bool identical = true;
  bool release_changes_tail = false;
  for (int i = 0; i < 4 * rate; ++i) {
    identical &= SameFrame(edges[i], split[i]);
    if (i > 2 * rate) {
      release_changes_tail |= !SameFrame(edges[i], hold[i]);
    }
  }
  CHECK(identical);
  CHECK(release_changes_tail);
}

void TestPitch() {
  test_checker.Start("TestPitch");
  for (int sign = -1; sign <= 1; sign += 2) {
    CHECK(Abyss::PitchOnNotch(sign * 0.05f));
    CHECK(!Abyss::PitchOnNotch(sign * 0.06f));
    CHECK(!Abyss::PitchOnNotch(float(sign)));
    const Abyss::Pitch centre = Abyss::MapPitch(sign * 0.05f);
    CHECK(centre.detune_mix == 0.0f);
    CHECK(centre.fifth_mix == 0.0f && centre.octave_mix == 0.0f);
    const Abyss::Pitch detune = Abyss::MapPitch(sign * 0.33f);
    CHECK(detune.detune == 0.09f && detune.detune_mix == 0.2f);
    CHECK(detune.fifth_mix == 0.0f && detune.octave_mix == 0.0f);
    const Abyss::Pitch fifth = Abyss::MapPitch(sign * 0.6f);
    CHECK(fifth.fifth == sign * 7.0f && fifth.fifth_mix == 0.2f);
    CHECK(fifth.detune_mix == 0.0f && fifth.octave_mix == 0.0f);
    const Abyss::Pitch end = Abyss::MapPitch(sign);
    CHECK(end.octave == sign * 12.0f && end.octave_mix == 0.2f);
    CHECK(end.detune_mix == 0.0f && end.fifth_mix == 0.0f);
  }
  for (int i = -100; i <= 100; ++i) {
    const Abyss::Pitch p = Abyss::MapPitch(float(i) / 100.0f);
    CHECK(p.detune_mix + p.fifth_mix + p.octave_mix <= 0.200001f);
  }
}

double MeasureFold(int rate, float pitch, double ratio, double crossing,
    bool hold) {
  const int window_size = 8192;
  const double tau = 6.283185307179586;
  const double tone = crossing * 0.5 / ratio;
  const double fold = 1.0 - tone * ratio;
  Abyss abyss;
  InitAbyss(&abyss, rate);
  const float room = hold ? 0.8f : 1.0f;
  const float decay = hold ? 0.85f : 1.0f;
  const Abyss::Controls c = {
    room, decay, 0.0f, 0.65f, 0.5f, pitch, 1.0f, 1.0f
  };
  double real[2] = { 0.0 };
  double imag[2] = { 0.0 };
  double window_sum = 0.0;
  const int begin = (hold ? 6 : 7) * rate / 2;
  const int end = begin + window_size;
  const int block_size = rate / 4000;
  for (int n = 0; n < end; n += block_size) {
    FloatFrame in[12];
    FloatFrame out[12];
    bool freeze[12];
    for (int i = 0; i < block_size; ++i) {
      in[i] = float(0.25 * sin(tau * tone * (n + i)));
      freeze[i] = hold && n + i >= 2 * rate;
    }
    abyss.Process(c, freeze, in, out, block_size);
    if (n >= begin) {
      for (int i = 0; i < block_size && n + i < end; ++i) {
        const int t = n + i - begin;
        const double window = 0.5 - 0.5 * cos(tau * t / (window_size - 1));
        const double cosine = window * cos(tau * fold * t);
        const double sine = window * sin(tau * fold * t);
        real[0] += cosine * out[i].l;
        real[1] += cosine * out[i].r;
        imag[0] += sine * out[i].l;
        imag[1] += sine * out[i].r;
        window_sum += window;
      }
    }
  }
  return (real[0] * real[0] + real[1] * real[1] +
      imag[0] * imag[0] + imag[1] * imag[1]) / (window_sum * window_sum);
}

void TestAbyssFold() {
  test_checker.Start("TestAbyssFold");
  CHECK(MeasureFold(32000, 0.6f, 1.498307077, 1.03, true) < 1e-11);
  CHECK(MeasureFold(32000, 1.0f, 2.0, 1.03, true) < 1e-11);
  // Probe farther into the stopbands with maximum room and decay.
  CHECK(MeasureFold(24000, 0.6f, 1.498307077, 1.314, false) < 1e-10);
  CHECK(MeasureFold(24000, 1.0f, 2.0, 1.15, false) < 1e-10);
}

// From the AC-coupled input, a frozen tail holds little DC on the DC-coupled
// outputs and keeps its level (#459). A chord with noise measures under
// -80 dBFS; the worst 30 Hz freeze instant found, -58 dBFS.
void TestFrozenDc(int rate) {
  test_checker.Start("TestFrozenDc");
  for (int stimulus = 0; stimulus < 2; ++stimulus) {
    Abyss abyss;
    InitAbyss(&abyss, rate);
    Abyss::Controls c = { 0.8f, 0.85f, 0.7f, 0.65f, 0.5f, 0.0f, 0.5f, 1.0f };
    const int block_size = rate / 4000;
    const int freeze_at = stimulus ? 2 * rate + 9 * rate / 37 : 2 * rate;
    double mean_l = 0.0, mean_r = 0.0, energy_early = 0.0, energy_late = 0.0;
    uint32_t seed = 1;
    for (int n = 0; n < 8 * rate; n += block_size) {
      FloatFrame in[12];
      FloatFrame out[12];
      bool freeze[12];
      for (int i = 0; i < block_size; ++i) {
        const int t = n + i;
        seed = seed * 1664525 + 1013904223;
        const float chord = 0.3f * sinf(float(t) * 0.031f) +
            0.2f * sinf(float(t) * 0.0517f) +
            0.05f * (float(seed >> 8) / 8388608.0f - 1.0f);
        const float low = 0.5f * sinf(2.0f * float(M_PI) * 30.0f *
            float(t) / float(rate));
        const float x = t < freeze_at ? (stimulus ? low : chord) : 0.0f;
        in[i].l = x;
        in[i].r = stimulus ? x : 0.7f * x;
        freeze[i] = t >= freeze_at;
      }
      abyss.Process(c, freeze, in, out, block_size);
      for (int i = 0; i < block_size; ++i) {
        const int t = n + i;
        const double e = double(out[i].l) * out[i].l +
            double(out[i].r) * out[i].r;
        if (t >= 3 * rate && t < 4 * rate) {
          energy_early += e;
        } else if (t >= 6 * rate) {
          energy_late += e;
          mean_l += out[i].l;
          mean_r += out[i].r;
        }
      }
    }
    mean_l /= 2.0 * rate;
    mean_r /= 2.0 * rate;
    energy_late /= 2.0;
    printf("Abyss %d Hz, %s: frozen mean %+.5f / %+.5f, late/early energy "
        "%.3f\n", rate, stimulus ? "30 Hz" : "chord", mean_l, mean_r,
        energy_late / energy_early);
    const double limit = stimulus ? 0.0016 : 0.0001;
    CHECK(fabs(mean_l) < limit && fabs(mean_r) < limit);
    CHECK(energy_late > 0.5 * energy_early);
  }
}

// Largest second difference of the output, a step detector for a smooth input.
// which: 0 nothing moves, 1 SHAPE walk, 2 SIZE walk, 3 SIZE knob jumps,
// 4 TIME and SIZE jump with Gravity fully CCW, 5 SHAPE jumps end to end,
// 6 Gravity jumps between noon and fully CW.
float Roughness(int which) {
  Abyss abyss;
  InitAbyss(&abyss, 48000);
  RandomWalkModulation walk;
  walk.Init(1.01f / 48000.0f);
  stmlib::Random::Seed(1);
  RandomizedParameter p;
  p.base = 0.5f;
  p.attenuverter = 1.0f;
  p.has_cv = false;
  p.cv = 0.0f;
  Abyss::Controls c = { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.0f, 0.5f, 1.0f };
  const bool freeze[12] = { false };
  float previous = 0.0f;
  float slope = 0.0f;
  float largest = 0.0f;
  float phase = 0.0f;
  for (int n = 0; n < 8 * 48000; n += 12) {
    if (which == 1) c.drift = p.value(&walk, 12, 1.0f, true);
    if (which == 2) c.decay = p.value(&walk, 12, 1.0f, true);
    if (which == 3) c.decay = (n / 24000) & 1 ? 1.0f : 0.2f;
    if (which == 5) c.drift = (n / 24000) & 1 ? 1.0f : 0.0f;
    if (which == 6) c.gravity = (n / 24000) & 1 ? 1.0f : 0.5f;
    if (which == 4) {
      c.gravity = 0.0f;
      c.room = c.decay = (n / 24000) & 1 ? 1.0f : 0.2f;
    }
    FloatFrame in[12];
    FloatFrame out[12];
    for (int i = 0; i < 12; ++i) {
      phase += 2.0f * float(M_PI) * 100.0f / 48000.0f;
      in[i].l = in[i].r = 0.2f * sinf(phase);
    }
    abyss.Process(c, freeze, in, out, 12);
    for (int i = 0; i < 12; ++i) {
      // fmaxf() would drop a NaN.
      CHECK(fabsf(out[i].l) < 100.0f);
      const float next = out[i].l - previous;
      // After a second the lines are full.
      if (n >= 48000) {
        largest = fmaxf(largest, fabsf(next - slope));
      }
      slope = next;
      previous = out[i].l;
    }
  }
  return largest;
}

// The drift depth and decay gain reach the output without steps. The drift
// rate still changes once per block (#615).
void TestAbyssRamp() {
  test_checker.Start("TestAbyssRamp");
  // Nothing moving: 4e-6. Stepping once per block: 5e-5, and 4e-3 at a jump.
  CHECK(Roughness(1) < 1.5e-5f);
  CHECK(Roughness(2) < 1.5e-5f);
  CHECK(Roughness(3) < 1e-3f);
  // Gravity's gain ramps too: unramped it gives 7e-3.
  CHECK(Roughness(4) < 1e-3f);
  // Slewed depth gives 6e-5 at a SHAPE jump; ramped over one block, 2e-3.
  CHECK(Roughness(5) < 3e-4f);
  // Gravity's depth is slewed too.
  CHECK(Roughness(6) < 3e-4f);
}

// A call without frames changes nothing: the next block still ramps.
void TestAbyssEmptyBlock() {
  test_checker.Start("TestAbyssEmptyBlock");
  float largest = 0.0f;
  std::vector<float> output[2];
  for (int empty = 0; empty < 2; ++empty) {
    Abyss abyss;
    InitAbyss(&abyss, 48000);
    Abyss::Controls c = { 0.5f, 0.2f, 0.5f, 0.5f, 0.5f, 0.0f, 0.5f, 1.0f };
    const bool freeze[12] = { false };
    FloatFrame in[12];
    FloatFrame out[12];
    float phase = 0.0f;
    for (int block = 0; block < 4000; ++block) {
      for (int i = 0; i < 12; ++i) {
        phase += 2.0f * float(M_PI) * 100.0f / 48000.0f;
        in[i].l = in[i].r = 0.2f * sinf(phase);
      }
      if (block == 3000) {
        c.decay = 1.0f;
        if (empty) {
          abyss.Process(c, freeze, in, out, 0);
        }
      }
      abyss.Process(c, freeze, in, out, 12);
      for (int i = 0; i < 12; ++i) {
        output[empty].push_back(out[i].l);
        largest = fmaxf(largest, fabsf(out[i].l));
      }
    }
  }
  CHECK(largest > 0.01f);
  CHECK(output[0] == output[1]);
}

int main() {
  for (size_t i = 0; i < sizeof(kRates) / sizeof(kRates[0]); ++i) {
    TestFrozenDc(kRates[i]);
  }
  TestAbyss();
  TestPitch();
  TestAbyssFold();
  TestAbyssRamp();
  TestAbyssEmptyBlock();
  TestAbyssSustained();
  for (size_t i = 0; i < sizeof(kRates) / sizeof(kRates[0]); ++i) {
    TestRightImpulse(kRates[i]);
    TestDry(kRates[i]);
    TestResetAndBanks(kRates[i]);
    TestFreezeEdges(kRates[i]);
  }
  return test_checker.failures() ? 1 : 0;
}
