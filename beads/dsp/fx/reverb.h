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
// Reverb.

#ifndef BEADS_DSP_FX_REVERB_H_
#define BEADS_DSP_FX_REVERB_H_

#ifdef TEST
#include <algorithm>
#include <cmath>
#endif  // TEST

#include "stmlib/stmlib.h"
#include "stmlib/dsp/parameter_interpolator.h"

#include "beads/dsp/frame.h"
#include "beads/dsp/fx/fx_engine.h"

namespace beads {

enum ReverbCharacter {
  REVERB_STOCK,
  REVERB_CLOUDS,
  REVERB_PLATE,
  REVERB_BLOOM
};

class Reverb {
 public:
  struct CharacterState {
    void Init(uint8_t new_character, float sample_rate);
    void Reset(float sample_rate);
    float Density(float level);

    uint8_t character;
    bool onset;
    float peak;
    float baseline;
    float progress;
    float density;
    float tick;
  };

  Reverb() { }
  ~Reverb() { }
  
  void Init(uint16_t* buffer, float sample_rate) {
    engine_.Init(buffer);
    // Read before the first render sets it. Reset keeps the last one, so a
    // ramp starts from the tail's decay.
    reverb_time_ = 0.0f;
    Reset(sample_rate);
  }
  
  void Reset(float sample_rate) {
    engine_.SetLFOFrequency(LFO_1, 0.5f / sample_rate);
    engine_.SetLFOFrequency(LFO_2, 0.3f / sample_rate);
    lp_ = 0.7f;
    lp_1_ = 0.0f;
    lp_2_ = 0.0f;
    mix_ = 0.0f;
    detector_mix_ = 0.0f;
    dry_ = 0.0f;
    wet_ = 0.0f;
    send_ = 0.0f;
    detector_send_ = 0.0f;
#ifdef TEST
    largest_step_ = 0.0f;
    last_decay_ = 0.0f;
#endif  // TEST
  }

  void RenderCharacter(CharacterState& state, FloatFrame* in_out, size_t size);

  void Process(FloatFrame* in_out, size_t size) {
    Tank<false>(in_out, size, 0.0f);
  }

  void ProcessClouds(FloatFrame* in_out, size_t size);

  // The same renders with the decay ramped from `from` to the one set.
  void Ramp(float from, FloatFrame* in_out, size_t size);
  void RampClouds(float from, FloatFrame* in_out, size_t size);
  void RampCharacter(
      CharacterState& state, float from, FloatFrame* in_out, size_t size);

  void Reset(float sample_rate, bool clear) {
    if (clear) {
      Clear();
    }
    Reset(sample_rate);
  }

  // Initialize the profile's decay before selecting a codec callback.
  static bool InitFixedDecay(uint8_t choice) {
    static const float feedback[] = { 0.0f, 0.3f, 0.6f, 0.85f };
    fixed_decay_ = choice < sizeof(feedback) / sizeof(feedback[0])
        ? feedback[choice] : 0.0f;
    return fixed_decay_ != 0.0f;
  }

  static inline float fixed_decay() { return fixed_decay_; }

  // REVERB at maximum leaves no dry signal. Set before audio starts.
  static inline void set_full_wet(bool full_wet) { full_wet_ = full_wet; }

  inline void set_mix(float mix) { mix_ = mix; }
  // With Full wet, Bloom still listens to the stock mix's send, so the
  // option leaves its decay.
  inline void set_mix(float stock, float full) {
    mix_ = stock;
    if (full_wet_) {
      detector_mix_ = stock;
      mix_ = full;
    }
  }
  inline void set_time(float reverb_time) { reverb_time_ = reverb_time; }
  inline float time() const { return reverb_time_; }
  inline void set_lp(float lp) { lp_ = lp; }
  inline void Clear() { engine_.Clear(); }

 private:
  template<bool kRamp>
  void Tank(FloatFrame* in_out, size_t size, float from) {
#include "beads/dsp/fx/reverb_tank.inc"
  }

  template<bool kRamp>
  void CloudsTank(FloatFrame* in_out, size_t size, float from);

  template<bool kRamp>
  void PlateTank(FloatFrame* in_out, size_t size, float from);

  template<bool full_wet, bool kRamp>
  void BloomTank(
      CharacterState& state, FloatFrame* in_out, size_t size, float from);

#ifdef TEST
  // The largest change of the decay between two samples.
  void TrackDecay(float decay) {
    largest_step_ = std::max(largest_step_, fabsf(decay - last_decay_));
    last_decay_ = decay;
  }
#endif  // TEST

  typedef FxEngine<32768, FORMAT_16_BIT> E;
  static float fixed_decay_;
  static bool full_wet_;
  E engine_;
  
  float mix_;
  float wet_;
  float dry_;
  float send_;
  float detector_mix_;
  float detector_send_;
  float reverb_time_;
#ifdef TEST
  float largest_step_;
  float last_decay_;
#endif  // TEST
  float lp_;
  
  float lp_1_;
  float lp_2_;
  
  DISALLOW_COPY_AND_ASSIGN(Reverb);
};

}  // namespace beads

#endif  // BEADS_DSP_FX_REVERB_H_
