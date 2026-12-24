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
// One Plaits voice recorded by the grains, with no input patched.

#ifndef BEADS_DSP_GRAIN_VOICE_H_
#define BEADS_DSP_GRAIN_VOICE_H_

#include "stmlib/stmlib.h"

#include "beads/dsp/plaits_voice.h"
#include "beads/dsp/processor.h"

namespace beads {

// Waveshaping: TIMBRE folds the wave from dark to bright without a gap, the
// voice never falls silent, and it is among the cheapest models.
const int kGrainVoiceModel = 9;
// About 2 o'clock, a smooth grain; delay mode's repeats take no tremolo.
const float kGrainVoiceShape = 0.66f;

class GrainVoice {
 public:
  GrainVoice() { }
  ~GrainVoice() { }

  void Init();
  // Builds the voice in kPlaitsVoiceRamSize bytes of ram.
  void Start(uint8_t* ram);
#ifdef PLAITS_BLOBS
  inline void set_region(const PlaitsRegion* region) {
    voice_.set_region(region);
    voice_.set_libraries(NULL);  // The model needs none.
  }
#endif  // PLAITS_BLOBS

  // Plays the voice into in. SHAPE sets its TIMBRE and PITCH its root, so p
  // leaves the grains a fixed envelope and only the random part of PITCH.
  void Render(
      Parameters* p,
      bool delay,
      PitchScale pitch_scale,
      FloatFrame* in,
      size_t size);

 private:
  PlaitsVoice voice_;
  RandomWalkModulation timbre_modulation_;
  PitchQuantizer pitch_quantizer_;
  float out_[plaits::kMaxBlockSize];  // Off the audio stack.

  DISALLOW_COPY_AND_ASSIGN(GrainVoice);
};

}  // namespace beads

#endif  // BEADS_DSP_GRAIN_VOICE_H_
