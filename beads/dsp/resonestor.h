// Copyright 2014 Emilie Gillet.
//
// Author: Emilie Gillet (emilie.o.gillet@gmail.com)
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
// Resonestor: two voices of four tuned feedback combs, from Matthias Puech's
// Parasites firmware for Clouds (MIT); ported to Beads' sample rates.

#ifndef BEADS_DSP_RESONESTOR_H_
#define BEADS_DSP_RESONESTOR_H_

#include "stmlib/stmlib.h"
#include "stmlib/dsp/filter.h"

#include "beads/dsp/frame.h"
#include "beads/dsp/fx/fx_engine.h"

namespace beads {

// Sizes for 48 kHz; lower rates use part of each line.
const int kResonestorMaxComb = 1500;
const size_t kResonestorBufferSize = 32768;

class Resonestor {
 public:
  // All 0..1 but pitch, in semitones from C4.
  struct Controls {
    float pitch;
    float chord;  // SIZE.
    float decay;  // DENSITY.
    float damping;  // SHAPE.
    float burst;  // TIME.
    float harmonics;  // FEEDBACK.
    float spread;  // REVERB: stereo and scatter.
    float mix;  // DRY/WET.
    bool button;  // SEED button.
    // A SEED pulse is on its way: the sounding voice keeps its pitch and
    // chord, which the CV already holds for the next one.
    bool hold_tuning;
  };

  Resonestor() { }
  ~Resonestor() { }

  void Init(float* buffer, float sample_rate);
  // trigger (the SEED jack) and freeze are per sample. A rising trigger, or
  // a button press, plays a burst and changes voice. Comb coefficients are
  // computed at most once per voice in a call.
  void Process(const Controls& controls, const bool* trigger,
      const bool* freeze, const FloatFrame* in, FloatFrame* out, size_t size);

  // For tests: the sounding voice and its comb taps, in samples.
  int voice() const { return voice_; }
  float tap(int part) const { return comb_delay_[part][voice_]; }
  float harmonic_tap(int part) const { return harmonic_delay_[part][voice_]; }
#ifdef TEST
  int configurations() const { return configurations_; }
#endif  // TEST

 private:
  void SetControls(const Controls& controls, bool trigger, bool freeze);
  void Configure();
  void Render(FloatFrame* in_out, size_t size);

  typedef FxEngine<kResonestorBufferSize, FORMAT_32_BIT> E;
  E engine_;

  float sample_rate_;

  // Parameters.
  float feedback_[2];
  float pitch_[2];
  float chord_[2];
  float narrow_[2];
  float damp_[2];
  float harmonicity_[2];
  float spread_amount_;
  float stereo_;
  float mix_;
  float burst_time_;
  float burst_comb_;
  float burst_duration_;
  bool trigger_;
  bool button_;
  bool freeze_;
  bool pluck_;
  uint8_t configured_;  // A bit per voice, in this call.
#ifdef TEST
  int configurations_;
#endif  // TEST

  // Internal state.
  float spread_delay_[3];
  float comb_period_[4][2];
  float comb_delay_[4][2];
  float harmonic_delay_[4][2];
  float comb_feedback_[4][2];

  float hp_[4][2];
  stmlib::Svf lp_[4][2];
  stmlib::Svf bp_[4][2];
  stmlib::Svf burst_lp_;

  int32_t voice_;

  DISALLOW_COPY_AND_ASSIGN(Resonestor);
};

}  // namespace beads

#endif  // BEADS_DSP_RESONESTOR_H_
