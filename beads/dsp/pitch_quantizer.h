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
// Fixed-root grain pitch quantization. Scales from Mutable Instruments Marbles.
// Recent notes: grains pick among the last notes sent to PITCH.

#ifndef BEADS_DSP_PITCH_QUANTIZER_H_
#define BEADS_DSP_PITCH_QUANTIZER_H_

#include "stmlib/stmlib.h"

namespace beads {

enum PitchScale {
  PITCH_SCALE_OFF,
  PITCH_SCALE_CHROMATIC,
  PITCH_SCALE_FIFTHS,
  PITCH_SCALE_MAJOR,
  PITCH_SCALE_MINOR,
  PITCH_SCALE_PENTATONIC_MAJOR,
  PITCH_SCALE_PENTATONIC_MINOR,
  PITCH_SCALE_PELOG,
  PITCH_SCALE_BHAIRAV,
  PITCH_SCALE_SHRI,
  PITCH_SCALE_LAST
};

enum RandomIntervals {
  RANDOM_INTERVALS_OFF,
  RANDOM_INTERVALS_FIFTHS,
  RANDOM_INTERVALS_RECENT_NOTES,
  RANDOM_INTERVALS_LAST
};

const uint8_t kMaxPitchScaleId = 15;
const uint8_t kMaxCustomScales = 14;
const uint8_t kMaxScaleDegrees = 24;
const size_t kScaleNameSize = 32;
const size_t kScaleRecordSize = 144;

struct PitchScaleDefinition {
  uint8_t id;
  uint8_t size;
  uint8_t color[3];
  uint8_t pulses;
  float period;
  char name[kScaleNameSize];
  float notes[kMaxScaleDegrees];
};

struct PitchScaleNotes {
  uint8_t offset;
  uint8_t size;
};

extern const float kPitchScaleNotes[];
extern const PitchScaleNotes kPitchScales[];

void ConfigurePitchScales(const PitchScaleDefinition* scales, size_t count,
    bool custom);
float QuantizePitch(float pitch, PitchScale scale);
float QuantizeFifths(float pitch);

// SysTick, before it publishes a new scale: every held note is forgotten,
// including in paths that are not playing.
void ForgetQuantizedNotes();
extern volatile uint32_t quantized_notes_epoch;

// Braids' quantizer hysteresis: a note holds 1/16 of a step past each midpoint.
class PitchQuantizer {
 public:
  PitchQuantizer() { }
  ~PitchQuantizer() { }

  void Init() {
    scale_ = kNoScale;
    epoch_ = 0;
    note_ = 0.0f;
    lower_bound_ = 1.0f;
    upper_bound_ = 0.0f;
  }

  // What Process would return, the held note unmoved.
  inline float Peek(float pitch, PitchScale scale) const {
    return Holds(pitch, scale) ? note_ : QuantizePitch(pitch, scale);
  }

  inline float Process(float pitch, PitchScale scale) {
    if (Holds(pitch, scale)) {
      return note_;
    }
    return Quantize(pitch, scale);
  }

 private:
  inline bool Holds(float pitch, PitchScale scale) const {
    return epoch_ == quantized_notes_epoch && scale == scale_ &&
        pitch >= lower_bound_ && pitch <= upper_bound_;
  }
  float Quantize(float pitch, PitchScale scale);

  static const uint8_t kNoScale = 0xff;
  uint8_t scale_;
  uint32_t epoch_;
  float note_;
  float lower_bound_;
  float upper_bound_;

  DISALLOW_COPY_AND_ASSIGN(PitchQuantizer);
};

// Main loop: Recent notes remembers the notes sent to PITCH; amount is the
// counter-clockwise PITCH attenurandomizer.
void RememberNote(RandomIntervals intervals, bool patched, float cv,
    float amount, uint32_t now);
// A counter-clockwise random offset on fifths and octaves, or a recent note.
float RandomStep(float offset);
// The newest note sent to PITCH with Recent notes on, or offset.
float NewestNote(float offset);

}  // namespace beads

#endif  // BEADS_DSP_PITCH_QUANTIZER_H_
