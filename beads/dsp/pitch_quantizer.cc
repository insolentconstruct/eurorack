// Copyright 2015 Emilie Gillet.
// Copyright 2026 Insolent Construct.
//
// Author: Emilie Gillet (emilie.o.gillet@gmail.com)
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
// Fixed-root grain pitch quantization, and the notes recently sent to PITCH.

#include "beads/dsp/pitch_quantizer.h"

#include <algorithm>
#include <cmath>

#include "stmlib/utils/random.h"

namespace beads {

// Marbles preset notes with weight >= 64, in semitones.
const float kPitchScaleNotes[] = {
  0.0000f, 1.0000f, 2.0000f, 3.0000f, 4.0000f, 5.0000f,
  6.0000f, 7.0000f, 8.0000f, 9.0000f, 10.0000f, 11.0000f,
  0.0000f, 7.0000f,
  0.0000f, 2.0004f, 3.9996f, 5.0004f, 6.9996f, 9.0000f, 11.0004f,
  0.0000f, 2.0004f, 3.0000f, 5.0004f, 6.9996f, 8.0004f, 9.9996f,
  // Pentatonics are subsets of Marbles' major/minor scales.
  0.0000f, 2.0004f, 3.9996f, 6.9996f, 9.0000f,
  0.0000f, 3.0000f, 5.0004f, 6.9996f, 9.9996f,
  0.0000f, 1.5300f, 7.0596f, 8.4804f,
  0.0000f, 0.9024f, 3.8628f, 4.9800f, 7.0200f, 7.9212f, 10.8828f,
  0.0000f, 2.0388f, 3.1560f, 4.9800f, 7.0200f, 9.0588f, 10.1748f,
};

const PitchScaleNotes kPitchScales[] = {
  { 0, 12 },
  { 12, 2 },
  { 14, 7 },
  { 21, 7 },
  { 28, 5 },
  { 33, 5 },
  { 38, 4 },
  { 42, 7 },
  { 49, 7 },
};

struct CustomPitchScale {
  uint8_t size;
  float period;
  float notes[kMaxScaleDegrees];
};

static bool custom_bank;
static CustomPitchScale custom_scales[kMaxPitchScaleId + 1];

void ConfigurePitchScales(const PitchScaleDefinition* scales, size_t count,
    bool custom) {
  custom_bank = custom;
  if (!custom) {
    return;
  }
  for (size_t i = 0; i <= kMaxPitchScaleId; ++i) {
    custom_scales[i].size = 0;
  }
  for (size_t i = 0; i < count && i < kMaxCustomScales; ++i) {
    const PitchScaleDefinition& from = scales[i];
    if (from.id < PITCH_SCALE_FIFTHS || from.id > kMaxPitchScaleId ||
        !from.size || from.size > kMaxScaleDegrees) {
      continue;
    }
    CustomPitchScale& to = custom_scales[from.id];
    to.size = from.size;
    to.period = from.period;
    for (size_t j = 0; j < from.size; ++j) {
      to.notes[j] = from.notes[j];
    }
  }
}

static float QuantizeDegrees(float pitch, const float* degrees,
    size_t size, float period) {
  const float root = floorf(pitch / period) * period;
  float lower = root;
  for (size_t i = 1; i <= size; ++i) {
    const float upper = root + (i == size ? period : degrees[i]);
    if (pitch <= 0.5f * (lower + upper)) {
      return lower;
    }
    lower = upper;
  }
  return lower;
}

// The degree k steps from the root; k = size is the next period's root.
static float Degree(const float* degrees, int size, float period, int k) {
  const int periods = k >= 0 ? k / size : -((size - 1 - k) / size);
  const int degree = k - periods * size;
  return float(periods) * period + (degree ? degrees[degree] : 0.0f);
}

volatile uint32_t quantized_notes_epoch;

void ForgetQuantizedNotes() {
  ++quantized_notes_epoch;
}

float PitchQuantizer::Quantize(float pitch, PitchScale scale) {
  epoch_ = quantized_notes_epoch;
  scale_ = scale;
  const float* degrees = NULL;
  int size = 0;
  float period = 12.0f;
  if (scale == PITCH_SCALE_CHROMATIC) {
    note_ = ceilf(pitch - 0.5f);
    lower_bound_ = note_ - 0.5625f;
    upper_bound_ = note_ + 0.5625f;
    return note_;
  } else if (custom_bank) {
    if (scale >= PITCH_SCALE_FIFTHS && scale <= kMaxPitchScaleId &&
        custom_scales[scale].size) {
      degrees = custom_scales[scale].notes;
      size = custom_scales[scale].size;
      period = custom_scales[scale].period;
    }
  } else if (scale >= PITCH_SCALE_FIFTHS && scale < PITCH_SCALE_LAST) {
    degrees = &kPitchScaleNotes[kPitchScales[scale - 1].offset];
    size = kPitchScales[scale - 1].size;
  }
  if (!size) {
    lower_bound_ = 1.0f;
    upper_bound_ = 0.0f;
    return pitch;
  }
  // As QuantizeDegrees, keeping the index of the chosen degree.
  const float root = floorf(pitch / period) * period;
  float lower = root;
  int k = 0;
  for (; k < size; ++k) {
    const float upper = root + (k + 1 == size ? period : degrees[k + 1]);
    if (pitch <= 0.5f * (lower + upper)) {
      break;
    }
    lower = upper;
  }
  note_ = lower;
  lower_bound_ = lower + 0.5625f * (
      root + Degree(degrees, size, period, k - 1) - lower);
  upper_bound_ = lower + 0.5625f * (
      root + Degree(degrees, size, period, k + 1) - lower);
  return note_;
}

float QuantizeFifths(float pitch) {
  return QuantizeDegrees(pitch, &kPitchScaleNotes[12], 2, 12.0f);
}

float QuantizePitch(float pitch, PitchScale scale) {
  if (scale == PITCH_SCALE_OFF) {
    return pitch;
  }
  if (scale == PITCH_SCALE_CHROMATIC) {
    return ceilf(pitch - 0.5f);
  }
  if (custom_bank) {
    if (scale < PITCH_SCALE_FIFTHS || scale > kMaxPitchScaleId ||
        !custom_scales[scale].size) {
      return pitch;
    }
    const CustomPitchScale& notes = custom_scales[scale];
    return QuantizeDegrees(pitch, notes.notes, notes.size, notes.period);
  }
  if (scale < PITCH_SCALE_FIFTHS || scale >= PITCH_SCALE_LAST) {
    return pitch;
  }
  const PitchScaleNotes& notes = kPitchScales[scale - 1];
  const float octave = floorf(pitch / 12.0f) * 12.0f;
  const float* degrees = &kPitchScaleNotes[notes.offset];
  float lower = octave;
  for (int i = 1; i <= notes.size; ++i) {
    const float upper = octave + (i == notes.size ? 12.0f : degrees[i]);
    if (pitch <= 0.5f * (lower + upper)) {
      return lower;
    }
    lower = upper;
  }
  return lower;
}

const size_t kNumRecentNotes = 8;
// A note is new once the CV holds within 0.1 semitone for 10 ms, at least
// half a semitone away from the last note.
const float kNoteTolerance = 0.1f;
const float kNoteMinimumStep = 0.5f;
const uint32_t kNoteSettleTime = 10;
// A CV that drifted there (a glide), not jumped a quarter semitone, then holds
// twice as long as its last drift took, up to a second.
const float kNoteJump = 0.25f;
const uint32_t kGlideSettleTime = 1000;

static volatile bool recent_notes_mode;
// Volatile keeps the slot write ahead of its publication to the interrupt.
static volatile float recent_notes[kNumRecentNotes];
static volatile size_t num_recent_notes;
static volatile size_t newest_note;
static volatile size_t recent_notes_count;
static float note_candidate;
static uint32_t note_candidate_time;
static uint32_t note_settle_time = kNoteSettleTime;
static float glide_start;
static uint32_t glide_start_time;

void RememberNote(RandomIntervals intervals, bool patched, float cv,
    float amount, uint32_t now) {
  const bool recent = intervals == RANDOM_INTERVALS_RECENT_NOTES;
  CONSTRAIN(amount, 0.0f, 1.0f);
  recent_notes_count = 1 + size_t(amount * float(kNumRecentNotes - 1) + 0.5f);
  // Unpatched, or in the synth, no notes are kept and the steps are Free.
  recent_notes_mode = recent;
  if (!recent || !patched) {
    num_recent_notes = 0;
    note_candidate = cv;
    note_candidate_time = now;
    note_settle_time = kNoteSettleTime;
    glide_start = cv;
    glide_start_time = now;
    return;
  }
  const float distance = fabsf(cv - note_candidate);
  if (distance > kNoteTolerance) {
    const uint32_t held = now - note_candidate_time;
    if (distance >= kNoteJump || held >= note_settle_time) {
      glide_start = cv;
      glide_start_time = now;
    }
    const uint32_t drift_time = std::min(held, kGlideSettleTime / 2);
    uint32_t settle_time = std::max(kNoteSettleTime, 2 * drift_time);
    // Twice the glide's average time per tolerance, so noise can't cut it.
    const float glide = fabsf(cv - glide_start);
    if (glide > 0.0f) {
      const float average = 2.0f * kNoteTolerance *
          float(now - glide_start_time);
      settle_time = average >= glide * float(kGlideSettleTime)
          ? kGlideSettleTime
          : std::max(settle_time, uint32_t(average / glide));
    }
    note_settle_time = distance >= kNoteJump ? kNoteSettleTime : settle_time;
    note_candidate = cv;
    note_candidate_time = now;
    return;
  }
  if (now - note_candidate_time < note_settle_time || (num_recent_notes &&
      fabsf(cv - recent_notes[newest_note]) < kNoteMinimumStep)) {
    return;
  }
  const size_t slot = (newest_note + 1) % kNumRecentNotes;
  recent_notes[slot] = cv;
  newest_note = slot;
  if (num_recent_notes < kNumRecentNotes) {
    ++num_recent_notes;
  }
}

float RandomStep(float offset) {
  if (!recent_notes_mode) {
    return QuantizeFifths(offset);
  }
  const size_t stored = num_recent_notes;
  if (!stored) {
    return offset;
  }
  const size_t count = std::min(size_t(recent_notes_count), stored);
  const size_t age = ((stmlib::Random::GetWord() >> 16) * count) >> 16;
  return recent_notes[(newest_note + kNumRecentNotes - age) % kNumRecentNotes];
}

float NewestNote(float offset) {
  if (!recent_notes_mode || !num_recent_notes) {
    return offset;
  }
  return recent_notes[newest_note];
}

}  // namespace beads
