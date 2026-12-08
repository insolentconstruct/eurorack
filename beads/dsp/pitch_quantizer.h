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

// Braids' quantizer hysteresis: a note holds 1/16 of a step past each midpoint.
class PitchQuantizer {
 public:
  PitchQuantizer() { }
  ~PitchQuantizer() { }

  void Init() {
    scale_ = kNoScale;
    note_ = 0.0f;
    lower_bound_ = 1.0f;
    upper_bound_ = 0.0f;
  }

  // While the scale is off: the next note is quantized afresh.
  inline void Reset() { scale_ = kNoScale; }

  // Each block: any change of scale, even one not used yet, forgets the note.
  inline void Follow(PitchScale scale) {
    if (scale != scale_) {
      scale_ = kNoScale;
    }
  }

  inline float Process(float pitch, PitchScale scale) {
    if (scale == scale_ && pitch >= lower_bound_ && pitch <= upper_bound_) {
      return note_;
    }
    return Quantize(pitch, scale);
  }

 private:
  float Quantize(float pitch, PitchScale scale);

  static const uint8_t kNoScale = 0xff;
  uint8_t scale_;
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
