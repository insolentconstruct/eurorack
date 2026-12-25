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
// A modulated feedback delay network using the recording banks.

#ifndef BEADS_DSP_FX_ABYSS_H_
#define BEADS_DSP_FX_ABYSS_H_

#include "stmlib/dsp/filter.h"

#include "beads/dsp/frame.h"

namespace beads {

class Abyss {
 public:
  struct Controls {
    float room;
    float decay;
    float drift;
    float diffusion;
    float gravity;
    float pitch;
    float tone;
    float mix;
  };

  struct Pitch {
    float detune;
    float detune_mix;
    float fifth;
    float fifth_mix;
    float octave;
    float octave_mix;
  };

  static bool PitchOnNotch(float position);
  static Pitch MapPitch(float position);

  Abyss() { }
  ~Abyss() { }

  // Call before Process and again when the rate or backing banks change.
  // Use 24, 32 or 48 kHz and writable, float-aligned banks of 512 and 256 KiB.
  // Init clears the histories. Keep both caller-owned banks exclusive while active.
  void Init(uint8_t* bank_0, uint8_t* bank_1, float rate);
  // Supply finite normalized controls in [0, 1], with pitch in [-1, 1].
  void Process(const Controls& controls, const bool* freeze,
      const FloatFrame* in, FloatFrame* out, size_t size);

 private:
  static const int kLines = 8;
  static const int kLinesInBank0 = 5;
  static const int kLineSize = 21504;
  static const int kPitchLineSize = 8960;  // The farthest pitch tap loads 8,929 at 48 kHz.
  static const int kDiffusionStages = 4;
  static const int kDiffuserSize = 2048;
  static const int kPitchLines = 3;
  static const int kShimmerVoices = 4;
  static const int kDetuneVoices = 2;
  static const int kPitchVoices = kDetuneVoices + kShimmerVoices;
  static const int kPitchMixes = 1 + kShimmerVoices;
  static const int kDetuneSections = 2;
  static const int kShimmerSections = 3;
  static const int kPitchSections = kDetuneSections + 2 * kShimmerSections;

  STATIC_ASSERT(((kLinesInBank0 - 1) * kLineSize +
      (kPitchLines + 1) * kPitchLineSize + kDiffusionStages * kDiffuserSize) *
      sizeof(float) <= 512 * 1024, abyss_bank_0);
  STATIC_ASSERT((kLines - kLinesInBank0) * kLineSize *
      sizeof(float) <= 256 * 1024, abyss_bank_1);

  STATIC_ASSERT((kDiffuserSize & (kDiffuserSize - 1)) == 0,
      abyss_diffuser_power_of_two);

  static float Read(const float* samples, int size, int write, float delay);
  float Diffuse(int stage, float input, int delay, float amount);
  float Shift(const float* samples, float* phase,
      float step, float base, float width) const;
  void Mix(float* taps) const;

  float* lines_[kLines];
  float* diffusers_;
  float* pitch_lines_[kPitchLines];
  stmlib::Svf pitch_filters_[kPitchSections];
  float damping_[kLines];
  float phase_[kLines];
  float frozen_delay_[kLines];
  float sample_rate_;
  float room_slew_;
  float control_slew_;
  float damping_coefficient_;
  float onset_coefficient_;
  float room_;
  float wet_;
  float frozen_;
  float onset_floor_;
  float elapsed_;
  float pitch_phase_[kPitchVoices];
  float pitch_mix_[kPitchMixes];
  float detune_step_[kDetuneVoices];
  float gravity_gain_;
  float gravity_depth_;  // Slewed.
  // Drift depth, slewed, and the last block's line gains, ramped per sample.
  float depth_;
  float gain_[kLines];
  bool was_frozen_;
  int write_;
  int pitch_write_;
  int diffusion_write_;

  DISALLOW_COPY_AND_ASSIGN(Abyss);
};

}  // namespace beads

#endif  // BEADS_DSP_FX_ABYSS_H_
