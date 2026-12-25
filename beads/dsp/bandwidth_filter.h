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
// A stereo low-pass/high-pass with one control: the delay mode's bandwidth
// filter, without resonance, for the granular output.

#ifndef BEADS_DSP_BANDWIDTH_FILTER_H_
#define BEADS_DSP_BANDWIDTH_FILTER_H_

#include <cmath>

#include "stmlib/stmlib.h"
#include "stmlib/dsp/filter.h"
#include "stmlib/dsp/units.h"

#include "beads/dsp/frame.h"
#include "beads/dsp/playback_options.h"

namespace beads {

// Offset from the centre per second: centre to end takes 25 ms.
const float kBandwidthSlewRate = 20.0f;

class BandwidthFilter {
 public:
  BandwidthFilter() { }

  // Sets the coefficients too.
  void Init() {
    filter_[0].Init();
    filter_[1].Init();
    Reset();
  }

  void Reset() {
    offset_ = 0.0f;
    wet_ = 0.0f;
    filter_[0].Reset();
    filter_[1].Reset();
  }

  inline bool bypassed() const {
    return offset_ == 0.0f && wet_ == 0.0f;
  }

  // The target is the control's distance from its centre, -0.5 to 0.5:
  // low-pass below, high-pass above.
  // Out of line: each options renderer would otherwise inline its own copy.
  void __attribute__((noinline)) Process(
      float target, float sample_rate, FloatFrame* out, size_t size) {
    // The other side is reached through the centre.
    if (target * offset_ < 0.0f) {
      target = 0.0f;
    }
    const float step = kBandwidthSlewRate * float(size) / sample_rate;
    const float previous = offset_;
    if (target > offset_ + step) {
      offset_ += step;
    } else if (target < offset_ - step) {
      offset_ -= step;
    } else {
      offset_ = target;
    }
    if (offset_ == 0.0f && wet_ == 0.0f) {
      return;
    }
    // The old side lasts until the offset is zero: the two never straddle it.
    const bool low_pass = previous + offset_ < 0.0f;
    // The delay filter's curve (multitap_delay.h), the same in Hz at any rate.
    // LP: -7 to -2 octaves. HP: -8 to -3 octaves.
    const float octave = (low_pass ? -2.0f : -8.0f) + offset_ * 10.0f;
    const float f = 0.49f * stmlib::SemitonesToRatio(12.0f * octave) *
        (48000.0f / sample_rate);
    // The cutoff is computed once per block and ramped to from the last one.
    float g = filter_[0].g();
    float h = filter_[0].h();
    filter_[0].set_f_q<stmlib::FREQUENCY_FAST>(f, kWideDetentQOffset);
    // Coming out of bypass there is no last one.
    if (wet_ == 0.0f) {
      g = filter_[0].g();
      h = filter_[0].h();
    }
    const float amount = fabsf(2.0f * offset_);
    const float wet_sqrt = amount * (2.0f - amount);
    const float wet = wet_sqrt * (2.0f - wet_sqrt);
    if (low_pass) {
      Render<stmlib::FILTER_MODE_LOW_PASS>(wet, g, h, out, size);
    } else {
      Render<stmlib::FILTER_MODE_HIGH_PASS>(wet, g, h, out, size);
    }
    // Stored exactly: an accumulated value need not reach zero.
    wet_ = wet;
    // No state is kept while bypassed.
    if (wet == 0.0f) {
      filter_[0].Reset();
      filter_[1].Reset();
    }
  }

 private:
  // From the wet amount and coefficients given to the new ones.
  template<stmlib::FilterMode mode>
  inline void Render(
      float target, float g, float h, FloatFrame* out, size_t size) {
    const float r = filter_[0].r();
    float wet = wet_;
    const float scale = 1.0f / float(size);
    const float increment = (target - wet) * scale;
    const float g_increment = (filter_[0].g() - g) * scale;
    const float h_increment = (filter_[0].h() - h) * scale;
    while (size--) {
      wet += increment;
      g += g_increment;
      h += h_increment;
      filter_[0].set_g_r_h(g, r, h);
      filter_[1].set(filter_[0]);
      out->l += (filter_[0].Process<mode>(out->l) - out->l) * wet;
      out->r += (filter_[1].Process<mode>(out->r) - out->r) * wet;
      ++out;
    }
  }

  stmlib::Svf filter_[2];
  float offset_;
  float wet_;

  DISALLOW_COPY_AND_ASSIGN(BandwidthFilter);
};

}  // namespace beads

#endif  // BEADS_DSP_BANDWIDTH_FILTER_H_
