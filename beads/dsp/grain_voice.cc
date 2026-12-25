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

#include "beads/dsp/grain_voice.h"

#include "plaits/dsp/engine/engine.h"

#include "beads/dsp/plaits_synth.h"

namespace beads {

// As a six-voice note in the centre.
const float kGrainVoiceGain = 0.5f;

void GrainVoice::Init() {
  timbre_modulation_.Init(1.01f / kSynthSampleRate);
  pitch_quantizer_.Init();
}

void GrainVoice::Start(uint8_t* ram) {
  Init();
#ifdef PLAITS_BLOBS
  voice_.Init(ram);
#else
  voice_.Init(ram, NULL);  // The model is not a 6-op one.
#endif  // PLAITS_BLOBS
  // The voice sounds on, unfiltered: no gate shapes it.
  voice_.BypassGate(kGrainVoiceModel);
}

void GrainVoice::Render(
    Parameters* p,
    bool delay,
    PitchScale pitch_scale,
    FloatFrame* in,
    size_t size) {
  float pitch = p->pitch.base + (p->pitch.has_cv ? p->pitch.cv : 0.0f);
  if (pitch_scale != PITCH_SCALE_OFF) {
    pitch = pitch_quantizer_.Process(pitch, pitch_scale);
  }

  PlaitsPatch patch;
  patch.model = kGrainVoiceModel;
  // Plaits' own oscillator stops at a quarter of the sample rate, 12 kHz, so
  // the top of PITCH plus CV holds there, as on Plaits.
  patch.note = kPlaitsRootNote + pitch;
  patch.harmonics = patch.morph = 0.5f;
  patch.timbre = p->shape.value(&timbre_modulation_, size, 1.0f, true);

  voice_.Render(
      patch, plaits::TRIGGER_UNPATCHED, false, 0.5f, 16, out_, size);
  for (size_t i = 0; i < size; ++i) {
    in[i] = out_[i] * kGrainVoiceGain;
  }

  p->shape.base = delay ? 0.0f : kGrainVoiceShape;
  p->shape.attenuverter = 0.0f;
  p->shape.has_cv = false;
  p->pitch.base = 0.0f;
  p->pitch.has_cv = false;
}

}  // namespace beads
