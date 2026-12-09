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
// Input gain DSP tests.

#include <algorithm>
#include <cmath>

#define private public
#include "beads/gain_control.h"
#undef private
#include "beads/test/test_checker.h"

using namespace beads;

// Static firmware storage zero-initializes manual_gain_ before Init().
static GainControl control;

FloatFrame Render(float level, uint8_t gain, int blocks, bool active) {
  Codec::Frame in[24];
  FloatFrame out[24];
  for (int i = 0; i < 24; ++i) {
    in[i].l = int32_t(level * 2147483648.0f);
    in[i].r = -in[i].l;
  }
  for (int i = 0; i < blocks; ++i) {
    control.Process(active, gain, false, false, in, out, 24);
  }
  return out[23];
}

void TestGainLearningWindow() {
  test_checker.Start("TestGainLearningWindow");
  control.Init(48000.0f, GainControl::SOFT_CLIPPING_MODE_OFF, true);
  Render(0.1f, 0, 1, true);
  CHECK(control.adjusting());
  Render(0.1f, 0, 1999, true);
  CHECK(control.adjusting());
  // The first second holds the detector at its initial value.
  CHECK(fabsf(Render(0.1f, 0, 1, true).l - 0.18f) < 0.001f);
  Render(0.1f, 0, 9998, true);
  CHECK(control.adjusting());
  Render(0.1f, 0, 1, true);
  CHECK(!control.adjusting());
  control.Restart();
  CHECK(control.adjusting());
  Render(0.1f, 1, 1, true);
  CHECK(!control.adjusting());
}

void TestGainHeadroomAndRise() {
  test_checker.Start("TestGainHeadroomAndRise");
  control.Init(48000.0f, GainControl::SOFT_CLIPPING_MODE_OFF, true);
  const float learned = Render(0.05f, 0, 14000, true).l;
  CHECK(fabsf(learned - 0.9f) < 0.002f);
  const float transient = Render(0.5f, 0, 1, true).l;
  const float settled = Render(0.5f, 0, 6000, true).l;
  CHECK(transient > 1.0f);
  CHECK(settled < transient * 0.2f);
  CHECK(fabsf(settled - 0.9f) < 0.002f);
}

void TestGainDigitalClipping() {
  test_checker.Start("TestGainDigitalClipping");
  control.Init(48000.0f, GainControl::SOFT_CLIPPING_MODE_OFF, true);
  const FloatFrame clean = Render(0.01f, 255, 2000, true);
  CHECK(fabsf(clean.l - 0.4f) < 0.0001f);
  CHECK(fabsf(clean.r + 0.4f) < 0.0001f);
  const FloatFrame clipped = Render(0.1f, 255, 1, true);
  CHECK(clipped.l == 1.0f);
  CHECK(clipped.r == -1.0f);
}

void TestGainTapeClipping() {
  test_checker.Start("TestGainTapeClipping");
  const GainControl::SoftClippingMode modes[] = {
    GainControl::SOFT_CLIPPING_MODE_ON,
    GainControl::SOFT_CLIPPING_MODE_DYNAMIC
  };
  for (int i = 0; i < 2; ++i) {
    control.Init(48000.0f, modes[i], true);
    const FloatFrame knee = Render(0.025f, 255, 2000, true);
    CHECK(knee.l > 0.6f && knee.l < 0.9f);
    CHECK(knee.r < -0.6f && knee.r > -0.9f);
    const FloatFrame overload = Render(0.1f, 255, 2000, true);
    CHECK(overload.l > knee.l && overload.l < 1.0f);
    CHECK(overload.r < knee.r && overload.r >= -1.0f);
  }
}

void TestGainNoiseAmplification() {
  test_checker.Start("TestGainNoiseAmplification");
  control.Init(48000.0f, GainControl::SOFT_CLIPPING_MODE_OFF, true);
  Codec::Frame in[24];
  FloatFrame out[24];
  uint32_t seed = 1;
  double early = 0.0;
  double late = 0.0;
  for (int block = 0; block < 16000; ++block) {
    for (int i = 0; i < 24; ++i) {
      seed = seed * 1664525u + 1013904223u;
      in[i].l = (int32_t(seed >> 16) - 32768) * 32;
      in[i].r = in[i].l;
    }
    control.Process(true, 0, false, false, in, out, 24);
    for (int i = 0; i < 24; ++i) {
      if (block < 100) {
        early += out[i].l * out[i].l;
      }
      if (block >= 15900) {
        late += out[i].l * out[i].l;
      }
    }
  }
  CHECK(late > early * 100.0);
  CHECK(fabsf(out[23].l / (float(in[23].l) / 2147483648.0f)
      - 40.0f) < 0.001f);
}

void TestInputAttenuation() {
  test_checker.Start("TestInputAttenuation");
  for (int clipping = 0; clipping < 3; ++clipping) {
    control.Init(48000.0f, GainControl::SoftClippingMode(clipping), true);
    control.set_attenuation(true);
    const float unity = Render(0.1f, 128, 2000, true).l;
    CHECK(unity > 0.09f && unity < 0.101f);
    CHECK(Render(0.1f, 120, 2000, true).l == unity);
    CHECK(Render(0.1f, 136, 2000, true).l == unity);
    CHECK(Render(0.1f, 119, 2000, true).l < unity);
    CHECK(Render(0.1f, 137, 2000, true).l > unity * 1.1f);
    const float attenuated = Render(0.1f, 60, 2000, true).l;
    CHECK(attenuated > 0.04f && attenuated < 0.06f);
    CHECK(Render(0.1f, 1, 2000, true).l == 0.0f);
    CHECK(Render(0.1f, 0, 14000, true).l >= 0.1f);
  }
}

void TestGainCeilings() {
  test_checker.Start("TestGainCeilings");
  const float gains[] = { 40.0f, 15.848932f, 7.943282f, 3.981072f };
  for (int value = 0; value < 4; ++value) {
    control.Init(48000.0f, GainControl::SOFT_CLIPPING_MODE_OFF, true);
    control.set_ceiling(value);
    control.Restart();
    Render(0.0f, 0, 16000, true);
    const float level = 0.0001f;
    CHECK(fabsf(Render(level, 0, 100, true).l / level - gains[value])
        < 0.001f);
    control.Restart();
    CHECK(control.adjusting());
    Render(0.01f, 0, 1, true);
    CHECK(fabsf(Render(level, 0, 16000, true).l / level - gains[value])
        < 0.001f);
    CHECK(!control.adjusting());
    CHECK(fabsf(Render(0.01f, 255, 2000, true).l - 0.4f) < 0.0001f);
  }
}

// A ceiling changed while playing ramps the gain down and back up, by at most
// 0.5 dB per 24-frame block, then lands on the new limit (#446).
void TestGainCeilingRamp() {
  test_checker.Start("TestGainCeilingRamp");
  control.Init(48000.0f, GainControl::SOFT_CLIPPING_MODE_OFF, true);
  control.Restart();
  const float level = 0.0001f;
  Render(0.0f, 0, 16000, true);
  CHECK(fabsf(Render(level, 0, 16000, true).l / level - 40.0f) < 0.001f);
  const float targets[3] = { 3.981072f, 15.848932f, 40.0f };
  const uint8_t values[3] = { 3, 1, 0 };
  float gain = Render(level, 0, 1, true).l / level;
  for (int t = 0; t < 3; ++t) {
    control.set_ceiling(values[t]);
    float largest = 1.0f;
    for (int block = 0; block < 2000; ++block) {
      const float next = Render(level, 0, 1, true).l / level;
      largest = std::max(largest, std::max(next / gain, gain / next));
      gain = next;
    }
    CHECK(largest < 1.06f);
    CHECK(fabsf(gain - targets[t]) < 0.001f);
  }
  // Ramped out, the stock gain path runs again.
  CHECK((control.process_ ==
      &GainControl::ProcessInternal<false, false, false>));
  // Also when a manual-gain soft clipping ramp-out ends in the same block.
  control.Init(48000.0f, GainControl::SOFT_CLIPPING_MODE_ON, true);
  control.set_ceiling(3);
  Render(level, 128, 100, true);
  control.set_ceiling(0);
  control.ramped_ceiling_ = 39.0f;
  control.set_soft_clipping_mode(GainControl::SOFT_CLIPPING_MODE_OFF);
  CHECK((control.process_ == &GainControl::ProcessRampOut<false, true>));
  Render(level, 128, 1, true);
  CHECK((control.process_ ==
      &GainControl::ProcessInternal<false, false, false>));
}

int main() {
  TestGainCeilingRamp();
  TestGainCeilings();
  TestInputAttenuation();
  TestGainLearningWindow();
  TestGainHeadroomAndRise();
  TestGainDigitalClipping();
  TestGainTapeClipping();
  TestGainNoiseAmplification();
  return test_checker.failures() ? 1 : 0;
}
