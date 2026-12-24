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
// The synth that is used when no external signal is available.

#ifndef BEADS_DSP_SYNTH_H_
#define BEADS_DSP_SYNTH_H_

#include "stmlib/stmlib.h"

#include "stmlib/dsp/hysteresis_quantizer.h"

#include "beads/dsp/processor.h"
#include "beads/dsp/wavetable_granular_player.h"
#include "beads/dsp/wavetable_voice.h"
#include "beads/dsp/fx/reverb.h"

namespace beads {

const float kSynthSampleRate = 48000.0f;

const size_t kNumBanks = 12;

class Synth {
 public:
  Synth() { }
  ~Synth() { }
  
  enum Resolution {
    RESOLUTION_4_BIT,
    RESOLUTION_16_BIT_6_BIT,
    RESOLUTION_7_BIT,
    RESOLUTION_16_BIT
  };
  
  void Init(uint16_t* reverb_buffer);
  void Reset();
  void SetCloudsStyle(bool clouds, bool clear) {
    clouds_style_ = clouds;
    reverb_.Reset(kSynthSampleRate, clear);
  }
  inline void EndClockTracking() {
    trigger_generator_.EndClockTracking();
    trigger_generator_.DropGate();
  }
  inline void DropGate() { trigger_generator_.DropGate(); }
  inline void HoldClock(size_t size, int edge) {
    trigger_generator_.Hold(size, edge);
  }
  void SetReverbCharacter(uint8_t character, bool clear) {
    reverb_character_.Init(character, kSynthSampleRate);
    SetCloudsStyle(character == REVERB_CLOUDS, clear);
  }
  
  void Render(
      SeedButtonState seed_button_state,
      const stmlib::GateFlags* seed_input,
      const bool* freeze,
      Resolution quality,
      const ModulatedParameter& density,
      const Parameters& parameters,
      const Processor::MixParameters& mix_parameters,
      FloatFrame* out,
      size_t size) {
    RenderBlock(false, false, seed_button_state, seed_input, freeze,
        quality, density, parameters, mix_parameters, out, size);
  }
  void RenderFixedDecay(
      SeedButtonState seed_button_state,
      const stmlib::GateFlags* seed_input,
      const bool* freeze,
      Resolution quality,
      const ModulatedParameter& density,
      const Parameters& parameters,
      const Processor::MixParameters& mix_parameters,
      FloatFrame* out,
      size_t size) {
    RenderBlock(true, false, seed_button_state, seed_input, freeze,
        quality, density, parameters, mix_parameters, out, size);
  }
  void RenderCharacter(
      SeedButtonState seed_button_state,
      const stmlib::GateFlags* seed_input,
      const bool* freeze,
      Resolution quality,
      const ModulatedParameter& density,
      const Parameters& parameters,
      const Processor::MixParameters& mix_parameters,
      FloatFrame* out,
      size_t size) {
    RenderBlock(true, true, seed_button_state, seed_input, freeze,
        quality, density, parameters, mix_parameters, out, size);
  }
  
  inline void set_output_limiter_mode(OutputLimiterMode mode) {
    output_limiter_mode_ = mode;
  }

  inline void set_stereo_width(float width, bool enabled) {
    wavetable_granular_player_.set_stereo_width(width, enabled);
  }

  inline void set_pitch_scale(PitchScale scale) {
    wavetable_granular_player_.set_pitch_scale(scale);
  }

  inline void set_random_intervals(bool intervals) {
    wavetable_granular_player_.set_random_intervals(intervals);
  }

  inline void set_legacy_stealing(bool legacy) {
    wavetable_granular_player_.set_legacy_stealing(legacy);
  }

  // Once per block, so hours without a grain never overflow its interval.
  inline void LimitGrainInterval() {
    wavetable_granular_player_.LimitInterval();
  }

 private:
  void RenderBlock(
      bool fixed_decay, bool character,
      SeedButtonState seed_button_state,
      const stmlib::GateFlags* seed_input,
      const bool* freeze,
      Resolution quality,
      const ModulatedParameter& density,
      const Parameters& parameters,
      const Processor::MixParameters& mix_parameters,
      FloatFrame* out,
      size_t size);

  TriggerGenerator trigger_generator_;
  
  float dry_;
  float wet_;
  
  Reverb reverb_;
  Limiter pre_reverb_limiter_;
  Limiter output_limiter_;
  OutputLimiterMode output_limiter_mode_;
  
  WavetableGranularPlayer wavetable_granular_player_;
  WavetableVoice wavetable_voice_;
  
  stmlib::HysteresisQuantizer2 bank_quantizer_;
  bool clouds_style_;
  
  Reverb::CharacterState reverb_character_;

  DISALLOW_COPY_AND_ASSIGN(Synth);
};

}  // namespace beads

#endif  // BEADS_DSP_SYNTH_H_
