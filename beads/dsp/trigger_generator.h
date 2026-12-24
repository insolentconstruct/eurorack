// Copyright 2017 Emilie Gillet.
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
// Generate the random or periodic pulse train used to trigger grains.

#ifndef BEADS_DSP_TRIGGER_GENERATOR_H_
#define BEADS_DSP_TRIGGER_GENERATOR_H_

#include "stmlib/dsp/hysteresis_quantizer.h"
#include "stmlib/utils/gate_flags.h"

#include <algorithm>

namespace beads {

enum SeedButtonState {
  SEED_BUTTON_STATE_OFF,
  SEED_BUTTON_STATE_ON,
  SEED_BUTTON_STATE_LOCKED,
  SEED_BUTTON_STATE_IGNORE,
  SEED_BUTTON_STATE_SYNC,
  SEED_BUTTON_STATE_ADD,
};

class TriggerGenerator {
 public:
  TriggerGenerator() { }
  ~TriggerGenerator() { }
  
  struct Output {
    bool trigger;
    bool gate;
    bool added;  // A Sync, Add or attack grain starts here.
    float fractional_sample;
    float regularity;
    float phase;
  };

  void Init(float sample_rate);

  // Tracked clock grains and gates stop until the divider's next edge.
  inline void EndClockTracking() {
    if (audio_rate_) {
      audio_rate_ = false;
      accept_pulse_ = false;
    }
  }

  // A block held silent counts toward a tracked clock's timeout, from an
  // edge seen in it (edge samples before its end) if any. A held OUT R gate
  // is dropped, as no output is written.
  inline void Hold(size_t size, int edge) {
    hold_ = 0;
    if (audio_rate_) {
      held_ = edge ? edge - elapsed_since_last_pulse_ : held_ + int(size);
      if (elapsed_since_last_pulse_ + held_ >= 4 * audio_rate_interval_) {
        EndClockTracking();
      }
    }
  }

  // OUT R no longer gives this generator's gates (audio output, delay taps or
  // another engine): a held gate must not be finished later.
  inline void DropGate() { hold_ = 0; }

  // OUT R: the gate, held at least 1 ms from an added grain (#581). Called
  // after any gating of it, so a rejected edge cannot cut an accepted gate,
  // and only while OUT R gives gates, with DropGate() otherwise.
  inline bool StretchGate(bool added, bool gate) {
    if (added && gate) {
      hold_ = min_gate_length_;
    }
    if (!hold_) {
      return gate;
    }
    --hold_;
    return true;
  }
  
  void Render(
      SeedButtonState seed_button_state,
      const stmlib::GateFlags* external_input,
      float density,
      float linear_fm,
      float exponential_fm,
      Output* out,
      size_t size,
      bool attack = false);
  
 private:
  // The clock or divider alone, without the added grains.
  void RenderClock(
      SeedButtonState seed_button_state,
      const stmlib::GateFlags* external_input,
      float density,
      float linear_fm,
      float exponential_fm,
      Output* out,
      size_t size);

  void RenderPulseTrain(
      const stmlib::GateFlags* gate_flags,
      float frequency,
      bool randomize,
      Output* out,
      size_t size);
  
  void RenderDivider(
      const stmlib::GateFlags* gate_flags,
      float density,
      Output* out,
      size_t size);

  float phase_;
  float frequency_;
  float target_frequency_;
  float frequency_lp_coefficient_;
  float ratio_;
  float one_hertz_;
  int division_;
  bool audio_rate_;
  
  stmlib::HysteresisQuantizer2 divider_quantizer_;

  float max_pulse_frequency_;
  int audio_rate_interval_;
  
  bool accept_pulse_;
  int pulse_count_;
  int elapsed_since_last_pulse_;
  // Samples held silent since the last edge, counted for the timeout only.
  int held_;
  // Samples OUT R stays high after an added grain.
  int min_gate_length_;
  int hold_;

  int divider_reset_interval_;
  int default_reset_interval_;
  
  stmlib::GateFlags previous_flags_;

  DISALLOW_COPY_AND_ASSIGN(TriggerGenerator);
};

}  // namespace beads

#endif  // BEADS_DSP_TRIGGER_GENERATOR_H_
