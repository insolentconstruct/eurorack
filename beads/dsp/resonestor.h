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
#include "beads/dsp/randomized_parameter.h"

namespace beads {

// Sizes for 48 kHz; lower rates use part of each line.
const int kResonestorMaxComb = 1500;
const size_t kResonestorBufferSize = 32768;

class Resonestor {
 public:
  // The controls with an attenurandomizer.
  enum RandomControl {
    RANDOM_PITCH,
    RANDOM_CHORD,
    RANDOM_DAMPING,
    RANDOM_BURST,
    RANDOM_LAST
  };

  // Knob plus CV, without randomness: what a value below is between draws.
  static float Steady(const RandomizedParameter& p) {
    return p.base + (p.has_cv ? std::max(p.attenuverter, 0.0f) * p.cv : 0.0f);
  }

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
    // The attenurandomizers, drawn once at each pluck for the voice it
    // starts and added to its pitch, chord, damping and burst.
    RandomizedParameter random[RANDOM_LAST];
  };

  Resonestor() { }
  ~Resonestor() { }

  void Init(float* buffer, float sample_rate);
  // trigger (the SEED jack), notice and freeze are per sample. A rising
  // trigger, or a button press, plays a burst and changes voice. notice is
  // set from the sample a pluck is asked for up to the one before it lands.
  // Comb coefficients are computed for the voices and tunings that sound: at
  // most twice per voice in a call, and again for each pluck that draws a new
  // pitch, chord or damping.
  void Process(const Controls& controls, const bool* trigger,
      const bool* notice, const bool* freeze, const FloatFrame* in,
      FloatFrame* out, size_t size);

  // For tests: the sounding voice and its comb taps, in samples.
  int voice() const { return voice_; }
  float tap(int part) const { return comb_delay_[part][voice_]; }
  float harmonic_tap(int part) const { return harmonic_delay_[part][voice_]; }
#ifdef TEST
  struct Trace {
    float tap[4][2];
    float harmonic[4][2];
    float duck[2];
    float written[2];  // Largest magnitude written to the voice's combs.
    float fade[2];
    float excitation[2];  // The gain of what is fed to the voice.
  };
  int configurations() const { return configurations_; }
  int clamped() const { return clamped_; }
  float feedback(int part, int v) const { return comb_feedback_[part][v]; }
  float ramp(int part, int v) const { return delay_[part][v]; }
  float harmonic_ramp(int part, int v) const { return harmonic_[part][v]; }
  float fade(int v) const { return fade_[v]; }
  float duck(int v) const { return duck_[v]; }
  float burst_time() const { return burst_time_; }
  float burst_comb() const { return burst_comb_; }
  float scatter() const { return spread_amount_; }
  void set_duck_off(bool off) { duck_off_ = off; }
  void set_forced_feedback(int v, float value) { forced_feedback_[v] = value; }
  // One entry is written per sample rendered.
  void set_trace(Trace* trace) { trace_ = trace; }
#endif  // TEST

 private:
  struct Coefficients {
    float g;
    float r;
  };

  void SetControls(const Controls& controls, bool trigger, bool freeze);
  void Configure();
  void Restart(int v);
  void Snap(int v);
  void OutputGains(int v, float* gains) const;
  void Bound(float* sample);
  void Render(FloatFrame* in_out, const bool* notice, size_t size,
      size_t remaining);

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
  float offset_[2][RANDOM_LAST];  // This pluck's draw.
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
  int clamped_;
  bool duck_off_;
  float forced_feedback_[2];
  Trace* trace_;
#endif  // TEST

  // Internal state.
  float spread_delay_[3];
  float comb_period_[4][2];
  float comb_delay_[4][2];
  float harmonic_delay_[4][2];
  float comb_feedback_[4][2];

  // Where the ramps toward those targets stand.
  float delay_[4][2];
  float harmonic_[4][2];
  float loop_[4][2];
  float gain_[2][2];
  float route_[2];
  float input_[2];  // Closes the sounding voice's input over a notice.

  // Per voice.
  float peak_[2];
  float duck_[2];
  float fade_[2];
  int age_[2];  // Samples since its pluck.
  float last_[2][2];  // Its part of the last output, left and right.
  float click_[2];  // What cut voices were playing, fading out.

  stmlib::Svf lp_[4][2];
  stmlib::Svf bp_[4][2];
  Coefficients lp_target_[4][2];
  Coefficients bp_target_[4][2];
  stmlib::Svf burst_lp_;

  int32_t voice_;

  DISALLOW_COPY_AND_ASSIGN(Resonestor);
};

}  // namespace beads

#endif  // BEADS_DSP_RESONESTOR_H_
