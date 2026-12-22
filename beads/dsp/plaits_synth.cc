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
// Six Plaits voices, played in place of the wavetable synth.

#include "beads/dsp/plaits_synth.h"

#include <algorithm>

#include "stmlib/utils/random.h"

namespace beads {

using namespace std;
using namespace stmlib;

// 10 Vpp per voice in the centre, as the wavetable synth's dry oscillator.
const float kPlaitsVoiceGain = 2.0f / 3.0f;
const float kModelHysteresis = 0.048f;
// Speech and LPC Words pick a synth or a word bank with HARMONICS. A new one
// cuts the word off and loads a bank, so a note keeps the one it started on.
const int kPlaitsSpeechModel = 15;
const int kPlaitsLpcWordsModel = 99;

#ifdef PLAITS_BLOBS
// Plaits' banks, until the profile's are set: green, red, yellow.
const uint8_t kPlaitsStockBanks[kNumPlaitsBanks][kPlaitsBankSize] = {
  { 8, 9, 10, 11, 12, 13, 14, 15 },
  { 16, 17, 18, 19, 20, 21, 22, 23 },
  { 0, 1, 2, 3, 4, 5, 6, 7 }
};
#else
// First model of each bank, in Plaits' order: green, red, yellow.
const uint8_t kPlaitsBankFirstModel[kNumPlaitsBanks] = { 8, 16, 0 };
#endif  // PLAITS_BLOBS

// The knob and CV, without the attenurandomizer's random part. Unclamped:
// a note's offset is added to it before the sum is clamped, as on Plaits.
inline float Steady(const RandomizedParameter& x) {
  float value = x.base;
  if (x.has_cv && x.attenuverter > 0.0f) {
    value += x.attenuverter * x.cv;
  }
  return value;
}

void PlaitsSynth::Init(uint16_t* reverb_buffer) {
  clouds_style_ = false;
  output_limiter_mode_ = OUTPUT_LIMITER_STOCK;
  const float sr = kSynthSampleRate;

  reverb_.Init(reverb_buffer, sr);
  reverb_character_.Init(REVERB_STOCK, sr);

  trigger_generator_.Init(sr);
  pre_reverb_limiter_.Init(1.0f / (sr * 4.0f), 0.9f);
  output_limiter_.Init(1.0f / (sr * 6.0f), 0.9f);
  harmonics_modulation_.Init(1.01f / sr);
  timbre_modulation_.Init(1.01f / sr);
  morph_modulation_.Init(1.01f / sr);
#ifdef PLAITS_BLOBS
  set_bank_table(kPlaitsStockBanks);
  region_ = NULL;
#endif  // PLAITS_BLOBS
  model_quantizer_.Init(kPlaitsBankSize, kModelHysteresis, false);
  set_bank(0);

  stereo_width_ = 0.0f;
  width_enabled_ = false;
  pitch_scale_ = PITCH_SCALE_OFF;
  pitch_quantizer_.Init();
}

void PlaitsSynth::InitVoices(uint8_t* ram) {
  // The first voice's RAM is scratch until the voice is built.
#ifdef PLAITS_BLOBS
  uint8_t* libraries = ram + kNumPlaitsVoices * kPlaitsVoiceRamSize;
  if (region_) {
    libraries_.Init(
        *region_, &plaits_blob_services, libraries, kPlaitsLibraryRamSize,
        ram, kPlaitsVoiceRamSize);
  }
#else
  PlaitsVoice::DecodeSpeechBanks(
      ram + kNumPlaitsVoices * kPlaitsVoiceRamSize, ram);
  const plaits::fm::Patch* fm_banks = PlaitsVoice::UnpackFmBanks(
      ram + kNumPlaitsVoices * kPlaitsVoiceRamSize + kPlaitsSpeechRamSize);
#endif  // PLAITS_BLOBS
  for (int i = 0; i < kNumPlaitsVoices; ++i) {
#ifdef PLAITS_BLOBS
    voice_[i].Init(ram + i * kPlaitsVoiceRamSize);
#else
    voice_[i].Init(ram + i * kPlaitsVoiceRamSize, fm_banks);
#endif  // PLAITS_BLOBS

    PlaitsPatch& patch = patch_[i];
    // Voices idle on model 0 until they play, as at power-on.
    patch.model = 0;
    patch.note = kPlaitsRootNote;
    patch.harmonics = patch.timbre = patch.morph = 0.5f;
    offset_[i].harmonics = offset_[i].timbre = offset_[i].morph = 0.0f;
    gain_l_[i] = gain_r_[i] = kPlaitsVoiceGain * 0.75f;
  }
  active_voice_ = 0;
  pitch_offset_ = 0.0f;
  noon_ = false;
  drone_ = false;
}

#ifdef PLAITS_BLOBS
void PlaitsSynth::set_region(const PlaitsRegion* region) {
  region_ = region;
  for (int i = 0; i < kNumPlaitsVoices; ++i) {
    voice_[i].set_region(region);
    voice_[i].set_libraries(&libraries_);
  }
}

void PlaitsSynth::set_bank(int bank) {
  bank_models_ = bank_table_[bank];
}
#else
void PlaitsSynth::set_bank(int bank) {
  first_model_ = kPlaitsBankFirstModel[bank];
}
#endif  // PLAITS_BLOBS

// The attenurandomizer's draw for a new note, before the clamp where CV can
// push it out of range.
inline float Draw(const RandomizedParameter& x) {
  return x.value(NULL, 0, 1.0f, !x.has_cv);
}

/* static */
bool PlaitsSynth::LatchesHarmonics(int model) {
  return model == kPlaitsSpeechModel || model == kPlaitsLpcWordsModel;
}

void PlaitsSynth::StartNote(const Parameters& p, int model) {
  active_voice_ = (active_voice_ + 1) % kNumPlaitsVoices;

  // Each note keeps its model and its random offsets from the knobs and CV.
  patch_[active_voice_].model = model;
  pitch_offset_ = p.pitch.value(NULL, 0, 24.0f, false) - p.pitch.base;
  NoteOffset& offset = offset_[active_voice_];
  // The random draw itself, so clipping at the note's start does not shrink
  // it. Without CV the draw is a blend that cannot clip.
  offset.harmonics = Draw(p.time) - Steady(p.time);
  offset.timbre = Draw(p.size) - Steady(p.size);
  offset.morph = Draw(p.shape) - Steady(p.shape);

  const float pan = width_enabled_
      ? 0.5f + stereo_width_ * (Random::GetFloat() - 0.5f)
      : 0.5f;
  SetPan(pan);
}

float PlaitsSynth::Note(float pitch) {
  if (pitch_scale_ != PITCH_SCALE_OFF) {
    pitch = pitch_quantizer_.Process(pitch, pitch_scale_);
  }
  return kPlaitsRootNote + pitch;
}

void PlaitsSynth::UpdatePatches(const Parameters& p, bool new_note) {
  // The newest note follows PITCH; earlier notes keep their own.
  patch_[active_voice_].note = Note(p.pitch.base + pitch_offset_);

  const float harmonics = Steady(p.time);
  const float timbre = Steady(p.size);
  const float morph = Steady(p.shape);
  for (int i = 0; i < kNumPlaitsVoices; ++i) {
    PlaitsPatch& patch = patch_[i];
    if (!LatchesHarmonics(patch.model) || (i == active_voice_ && new_note)) {
      patch.harmonics = harmonics + offset_[i].harmonics;
      CONSTRAIN(patch.harmonics, 0.0f, 1.0f);
    }
    patch.timbre = timbre + offset_[i].timbre;
    patch.morph = morph + offset_[i].morph;
    CONSTRAIN(patch.timbre, 0.0f, 1.0f);
    CONSTRAIN(patch.morph, 0.0f, 1.0f);
  }
}

void PlaitsSynth::SetPan(float pan) {
  gain_l_[active_voice_] = kPlaitsVoiceGain * (1.0f - pan) * (1.0f + pan);
  gain_r_[active_voice_] = kPlaitsVoiceGain * pan * (2.0f - pan);
}

void PlaitsSynth::RenderBlock(
    bool fixed_decay, bool character,
    SeedButtonState seed_button_state,
    const stmlib::GateFlags* seed_input,
    const bool* freeze,
    Synth::Resolution resolution,
    const ModulatedParameter& density,
    const Parameters& parameters,
    const Processor::MixParameters& mix_parameters,
    FloatFrame* out,
    size_t size) {

  Parameters p = parameters;
  p.pitch.base = p.pitch.base + (p.pitch.has_cv ? p.pitch.cv : 0.0f);
  p.pitch.has_cv = false;

  float expo_fm_amount = 20.0f * (fabsf(density.base - 0.5f) - 0.225f);
  CONSTRAIN(expo_fm_amount, 0.0f, 1.0f);

  TriggerGenerator::Output triggers[size];
  trigger_generator_.Render(
      seed_button_state,
      seed_input,
      density.base,
      (1.0f - expo_fm_amount) * density.cv,
      expo_fm_amount * density.cv,
      triggers,
      size);

  bool trigger = false;
  bool gate = false;
  bool sustain = false;
  for (size_t i = 0; i < size; ++i) {
    trigger = trigger || triggers[i].trigger;
    gate = gate || triggers[i].gate;
    sustain = sustain || freeze[i];
  }

  // DENSITY at noon with SEED unpatched drones, as Plaits with TRIG
  // unpatched, until a SEED press plays a note.
  float d = density.base + (1.0f - expo_fm_amount) * density.cv;
  CONSTRAIN(d, 0.0f, 1.0f);
  const bool noon = !seed_input && d >= 0.48f && d <= 0.52f;
  if (noon && !noon_) {
    drone_ = true;
    // Use a fixed position for this drone without advancing the shared RNG.
    drone_pan_ = float(Random::state() >> 16) / 65536.0f - 0.5f;
  }
  noon_ = noon;
  drone_ = drone_ && noon && !trigger;

#ifdef PLAITS_BLOBS
  const int model = bank_models_[
      model_quantizer_.Process(mix_parameters.feedback)];
#else
  const int model = first_model_ +
      model_quantizer_.Process(mix_parameters.feedback);
#endif  // PLAITS_BLOBS
  if (trigger) {
    StartNote(p, model);
  } else if (drone_) {
    SetPan(0.5f + (width_enabled_ ? stereo_width_ * drone_pan_ : 0.0f));
    patch_[active_voice_].model = model;
    // The drone's offsets wander; they stay on the voice when it ends.
    pitch_offset_ = 0.0f;
    NoteOffset& offset = offset_[active_voice_];
    offset.harmonics = p.time.value(
        &harmonics_modulation_, size, 1.0f, false) - Steady(p.time);
    offset.timbre = p.size.value(
        &timbre_modulation_, size, 1.0f, false) - Steady(p.size);
    offset.morph = p.shape.value(
        &morph_modulation_, size, 1.0f, false) - Steady(p.shape);
  }
  UpdatePatches(p, trigger || drone_);

  const int bit_shift[4] = { 4, 6, 7, 16 };

  FloatFrame zero;
  zero = 0.0f;
  fill(&out[0], &out[size], zero);
  for (int v = 0; v < kNumPlaitsVoices; ++v) {
    const bool active = v == active_voice_;
    const int voice_trigger = active && drone_
        ? plaits::TRIGGER_UNPATCHED
        : (active && trigger ? plaits::TRIGGER_RISING_EDGE : 0) |
            ((active && gate) || sustain ? plaits::TRIGGER_HIGH : 0);
    float voice_out[size];
    voice_[v].Render(
        patch_[v],
        voice_trigger,
        sustain,
        mix_parameters.dry_wet,
        bit_shift[resolution],
        voice_out,
        size);
    const float gain_l = gain_l_[v];
    const float gain_r = gain_r_[v];
    for (size_t i = 0; i < size; ++i) {
      out[i].l += voice_out[i] * gain_l;
      out[i].r += voice_out[i] * gain_r;
    }
  }

  pre_reverb_limiter_.Process(out, size);

  // Reverb.
  const float reverb = mix_parameters.reverb_amount;
  const float reverb_mix = reverb * reverb * 0.8f;
  const float reverb_time = reverb * reverb * reverb;
  const float decay = fixed_decay ? Reverb::fixed_decay() : 0.0f;
  reverb_.set_mix(reverb_mix);
  reverb_.set_time(fixed_decay && (!character || decay)
      ? decay : 0.3f + 0.6f * reverb_time);
  reverb_.set_lp(0.6f);
  if (character) {
    reverb_.RenderCharacter(reverb_character_, out, size);
  } else if (clouds_style_) {
    reverb_.ProcessClouds(out, size);
  } else {
    reverb_.Process(out, size);
  }

  // Final clipping/limiting
  output_limiter_.ProcessOutput(
      out, size, output_limiter_mode_, kSynthSampleRate);

  if (mix_parameters.output_gate) {
    for (size_t i = 0; i < size; ++i) {
      out[i].l = (out[i].l + out[i].r) * 0.5f;
      out[i].r = triggers[i].gate ? -0.8f : 0.0f;
    }
  }
}

}  // namespace beads
