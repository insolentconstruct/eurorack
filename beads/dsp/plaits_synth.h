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

#ifndef BEADS_DSP_PLAITS_SYNTH_H_
#define BEADS_DSP_PLAITS_SYNTH_H_

#include "stmlib/stmlib.h"
#include "stmlib/dsp/hysteresis_quantizer.h"

#include "beads/dsp/plaits_voice.h"
#include "beads/dsp/processor.h"
#include "beads/dsp/synth.h"
#include "beads/dsp/fx/reverb.h"

namespace beads {

const int kNumPlaitsVoices = 6;

// C3, as the wavetable synth. Plaits tunes for 47872 Hz; Beads plays at
// 47991 Hz, 4.3 cents higher.
const float kPlaitsRootNote = 48.0f - 0.0429f;

// Engine RAM for all voices and the banks they share, lent by the caller
// while the synth plays.
#ifdef PLAITS_BLOBS
const size_t kPlaitsSynthRamSize = kNumPlaitsVoices * kPlaitsVoiceRamSize +
    kPlaitsLibraryRamSize;
#else
const size_t kPlaitsSynthRamSize = kNumPlaitsVoices * kPlaitsVoiceRamSize +
    kPlaitsSpeechRamSize + kPlaitsFmBanksRamSize;
#endif  // PLAITS_BLOBS

// Banks in Plaits' order: green, red, yellow.
const int kNumPlaitsBanks = 3;

class PlaitsSynth {
 public:
  PlaitsSynth() { }
  ~PlaitsSynth() { }

  void Init(uint16_t* reverb_buffer);
  // Builds the voices in kPlaitsSynthRamSize bytes of ram.
  void InitVoices(uint8_t* ram);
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
      Synth::Resolution resolution,
      const ModulatedParameter& density,
      const Parameters& parameters,
      const Processor::MixParameters& mix_parameters,
      FloatFrame* out,
      size_t size) {
    RenderBlock(false, false, seed_button_state, seed_input, freeze,
        resolution, density, parameters, mix_parameters, out, size);
  }
  void RenderFixedDecay(
      SeedButtonState seed_button_state,
      const stmlib::GateFlags* seed_input,
      const bool* freeze,
      Synth::Resolution resolution,
      const ModulatedParameter& density,
      const Parameters& parameters,
      const Processor::MixParameters& mix_parameters,
      FloatFrame* out,
      size_t size) {
    RenderBlock(true, false, seed_button_state, seed_input, freeze,
        resolution, density, parameters, mix_parameters, out, size);
  }
  void RenderCharacter(
      SeedButtonState seed_button_state,
      const stmlib::GateFlags* seed_input,
      const bool* freeze,
      Synth::Resolution resolution,
      const ModulatedParameter& density,
      const Parameters& parameters,
      const Processor::MixParameters& mix_parameters,
      FloatFrame* out,
      size_t size) {
    RenderBlock(true, true, seed_button_state, seed_input, freeze,
        resolution, density, parameters, mix_parameters, out, size);
  }

  inline void set_output_limiter_mode(OutputLimiterMode mode) {
    output_limiter_mode_ = mode;
  }

  inline void set_stereo_width(float width, bool enabled) {
    stereo_width_ = width;
    width_enabled_ = enabled;
  }

  inline void set_pitch_scale(PitchScale scale) {
    pitch_scale_ = scale;
  }

  void set_bank(int bank);
#ifdef PLAITS_BLOBS
  // Each bank's eight model IDs: the profile's (Plaits' three by default).
  inline void set_bank_table(const uint8_t (*banks)[kPlaitsBankSize]) {
    bank_table_ = banks;
  }
  void set_region(const PlaitsRegion* region);
#endif  // PLAITS_BLOBS

 private:
  void RenderBlock(
      bool fixed_decay, bool character,
      SeedButtonState seed_button_state,
      const stmlib::GateFlags* seed_input,
      const bool* freeze,
      Synth::Resolution resolution,
      const ModulatedParameter& density,
      const Parameters& parameters,
      const Processor::MixParameters& mix_parameters,
      FloatFrame* out,
      size_t size);

  // A note's random part, added to the knobs and CV while it sounds.
  struct NoteOffset {
    float harmonics;
    float timbre;
    float morph;
  };

  void StartNote(const Parameters& p, int model);
  // new_note also sets HARMONICS on the newest voice where it latches.
  void UpdatePatches(const Parameters& p, bool new_note);
  // One voice from the controls, TIME, SIZE and SHAPE.
  void UpdatePatch(int i, const float* controls, bool new_note);
  static bool LatchesHarmonics(int model);
  // Models that keep the pitch a note started with.
  static bool LatchesPitch(int model);
  // Models that keep the SIZE a note started with.
  static bool LatchesTimbre(int model);
  // An older note of these holds TIME, SIZE and SHAPE.
  static bool HoldsWhenOlder(int model);
  // PITCH in semitones, on the scale, as a Plaits note.
  float Note(float pitch);

  TriggerGenerator trigger_generator_;

  Reverb reverb_;
  Limiter pre_reverb_limiter_;
  Limiter output_limiter_;
  OutputLimiterMode output_limiter_mode_;

  PlaitsVoice voice_[kNumPlaitsVoices];
  PlaitsPatch patch_[kNumPlaitsVoices];
  float gain_l_[kNumPlaitsVoices];
  float gain_r_[kNumPlaitsVoices];
  int active_voice_;

  stmlib::HysteresisQuantizer2 model_quantizer_;
#ifdef PLAITS_BLOBS
  const uint8_t (*bank_table_)[kPlaitsBankSize];
  const uint8_t* bank_models_;
  const PlaitsRegion* region_;
  PlaitsLibraries libraries_;
#else
  int first_model_;
#endif  // PLAITS_BLOBS
  float stereo_width_;
  bool width_enabled_;
  PitchScale pitch_scale_;
  bool clouds_style_;

  Reverb::CharacterState reverb_character_;
  // Newer members follow, so those above keep their offsets.
  PitchQuantizer pitch_quantizer_;
  NoteOffset offset_[kNumPlaitsVoices];
  // The newest note's random semitones from PITCH.
  float pitch_offset_;
  // The controls the voices last followed, the voice whose turn it was and
  // the turns left.
  float followed_[3];
  int turn_;
  int turns_;

  DISALLOW_COPY_AND_ASSIGN(PlaitsSynth);
};

}  // namespace beads

#endif  // BEADS_DSP_PLAITS_SYNTH_H_
