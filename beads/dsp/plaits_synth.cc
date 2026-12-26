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
// A control moves once it is this far from where the voices last followed it:
// above the noise of a pot or CV at rest.
const float kControlThreshold = 0.002f;
// Speech and LPC Words pick a synth or a word bank with HARMONICS, and Shakers
// an instrument. A new one cuts off what sounds, so a note keeps the one it
// started on.
const int kPlaitsSpeechModel = 15;
const int kPlaitsLpcWordsModel = 99;
const int kPlaitsShakersModel = 84;
// A PITCH change steps the output of these, or grows Shakers' resonators
// (#640), by more than it does any model that follows: a note keeps its pitch.
const int kPlaitsLockstepModel = 34;
const int kPlaitsBuzzModel = 49;
const int kPlaitsPluckedModel = 60;
const int kPlaitsFlutedModel = 69;
const int kPlaitsSawCombModel = 75;
const int kPlaitsBrassModel = 85;
// Wave Scan's SIZE steps the output the same way.
const int kPlaitsWaveScanModel = 67;
// Older notes of these cost too much to change while they sound, so they hold
// once a newer note starts.
const int kPlaitsChordsModel = 14;
const int kPlaitsQuestionMarkModel = 70;
const int kPlaitsAnalogPercussionModel = 91;
const int kPlaitsBubbleTimeModel = 93;
const int kPlaitsZxPhaseModel = 94;
const int kPlaitsZxPulseModel = 95;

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
  // Out of any control's reach, so the first block is a move.
  followed_[0] = followed_[1] = followed_[2] = -10.0f;
  turn_ = turns_ = 0;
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
  return model == kPlaitsSpeechModel || model == kPlaitsLpcWordsModel ||
      model == kPlaitsShakersModel;
}

/* static */
bool PlaitsSynth::LatchesPitch(int model) {
  switch (model) {
    case kPlaitsLockstepModel:
    case kPlaitsBuzzModel:
    case kPlaitsPluckedModel:
    case kPlaitsFlutedModel:
    case kPlaitsSawCombModel:
    case kPlaitsShakersModel:
    case kPlaitsBrassModel:
      return true;
    default:
      return false;
  }
}

/* static */
bool PlaitsSynth::LatchesTimbre(int model) {
  return model == kPlaitsWaveScanModel;
}

/* static */
bool PlaitsSynth::HoldsWhenOlder(int model) {
  switch (model) {
    case kPlaitsChordsModel:
    case kPlaitsQuestionMarkModel:
    case kPlaitsAnalogPercussionModel:
    case kPlaitsBubbleTimeModel:
    case kPlaitsZxPhaseModel:
    case kPlaitsZxPulseModel:
      return true;
    default:
      return false;
  }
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
  gain_l_[active_voice_] = kPlaitsVoiceGain * (1.0f - pan) * (1.0f + pan);
  gain_r_[active_voice_] = kPlaitsVoiceGain * pan * (2.0f - pan);
}

float PlaitsSynth::Note(float pitch) {
  if (pitch_scale_ != PITCH_SCALE_OFF) {
    pitch = pitch_quantizer_.Process(pitch, pitch_scale_);
  }
  return kPlaitsRootNote + pitch;
}

void PlaitsSynth::UpdatePatch(int i, const float* controls, bool new_note) {
  PlaitsPatch& patch = patch_[i];
  if (!LatchesHarmonics(patch.model) || new_note) {
    patch.harmonics = controls[0] + offset_[i].harmonics;
    CONSTRAIN(patch.harmonics, 0.0f, 1.0f);
  }
  if (!LatchesTimbre(patch.model) || new_note) {
    patch.timbre = controls[1] + offset_[i].timbre;
    CONSTRAIN(patch.timbre, 0.0f, 1.0f);
  }
  patch.morph = controls[2] + offset_[i].morph;
  CONSTRAIN(patch.morph, 0.0f, 1.0f);
}

void PlaitsSynth::UpdatePatches(const Parameters& p, bool new_note) {
  // The newest note follows PITCH; earlier notes keep their own.
  PlaitsPatch& newest = patch_[active_voice_];
  if (new_note || !LatchesPitch(newest.model)) {
    newest.note = Note(p.pitch.base + pitch_offset_);
  }

  const float controls[3] = { Steady(p.time), Steady(p.size), Steady(p.shape) };
  bool moved = false;
  for (int i = 0; i < 3; ++i) {
    moved = moved || fabsf(controls[i] - followed_[i]) > kControlThreshold;
  }
  if (moved) {
    copy(&controls[0], &controls[3], &followed_[0]);
    turns_ = kNumPlaitsVoices;
  }
  if (moved || new_note) {
    // A new note reads the followed values, as the pass does, so a pass that
    // reaches it writes what it already has.
    UpdatePatch(active_voice_, followed_, new_note);
  }
  // The other voices take their turns, one a block, until each has had one:
  // a full pass takes 1.5 ms.
  if (turns_) {
    --turns_;
    turn_ = (turn_ + 1) % kNumPlaitsVoices;
    if (!HoldsWhenOlder(patch_[turn_].model)) {
      UpdatePatch(turn_, followed_, false);
    }
  }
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
  p.pitch.AddCv();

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

#ifdef PLAITS_BLOBS
  const int model = bank_models_[
      model_quantizer_.Process(mix_parameters.feedback)];
#else
  const int model = first_model_ +
      model_quantizer_.Process(mix_parameters.feedback);
#endif  // PLAITS_BLOBS
  if (trigger) {
    StartNote(p, model);
  }
  UpdatePatches(p, trigger);

  const int bit_shift[4] = { 4, 6, 7, 16 };

  FloatFrame zero;
  zero = 0.0f;
  fill(&out[0], &out[size], zero);
  for (int v = 0; v < kNumPlaitsVoices; ++v) {
    const bool active = v == active_voice_;
    const int voice_trigger =
        (active && trigger ? plaits::TRIGGER_RISING_EDGE : 0) |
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
  reverb_.set_mix(reverb_mix, reverb * reverb);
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
      out[i].r = trigger_generator_.StretchGate(
          triggers[i].added, triggers[i].gate) ? -0.8f : 0.0f;
    }
  } else {
    trigger_generator_.DropGate();
  }
}

}  // namespace beads
