// Copyright 2019 Emilie Gillet.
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
// Settings storage.

#include "beads/settings.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "stmlib/system/storage.h"

namespace beads {

using namespace std;

#define FIX_OUTLIER(destination, expected_value) if (fabsf(destination / expected_value - 1.0f) > 0.25f) { destination = expected_value; }
#define FIX_OUTLIER_ABSOLUTE(destination, expected_value) if (fabsf(destination - expected_value) > 0.1f) { destination = expected_value; }

bool Settings::Init(bool recovery_mode) {
  AdcCalibrationData calibration;
  calibration.scale = -2.0f;
  calibration.offset = 1.0f;
  persistent_data_.adc_calibration[CV_ADC_CHANNEL_ASSIGN] = calibration;
  persistent_data_.adc_calibration[CV_ADC_CHANNEL_DENSITY] = calibration;

  calibration.scale = -3.2f;
  calibration.offset = 1.6f;
  persistent_data_.adc_calibration[CV_ADC_CHANNEL_TIME] = calibration;
  persistent_data_.adc_calibration[CV_ADC_CHANNEL_SIZE] = calibration;
  persistent_data_.adc_calibration[CV_ADC_CHANNEL_SHAPE] = calibration;

  calibration.scale = -120.0f;
  calibration.offset = 60.0f;
  persistent_data_.adc_calibration[CV_ADC_CHANNEL_PITCH] = calibration;
  
  state_.media = 3;
  state_.assignable_cv_destination = 0;
  state_.assignable_cv_amount[0] = 255;
  state_.assignable_cv_amount[1] = 0;
  state_.assignable_cv_amount[2] = 128;
  state_.gain = 0;
  state_.gate_output_mode = 0;
  state_.frozen = 0;
  state_.disable_autosave = 0;
  state_.monophonic_mode = 0;
  fill(&state_.padding[0], &state_.padding[sizeof(state_.padding)], 0);
  fill(
      &persistent_data_.padding[0],
      &persistent_data_.padding[sizeof(persistent_data_.padding)],
      0);
  factory_ = persistent_data_;
  const PersistentData& factory = factory_;
  const State defaults = state_;
  repair_ = STORAGE_REPAIR_NONE;
  
  Flash::Init();  // Every write checks the supply from here on.
  chunk_storage_.set_calibration_check(
      &CalibrationPlausible, &CalibrationSane, &factory_);
  StorageStatus status = chunk_storage_.Init(&persistent_data_, &state_);
  
  // A lost, implausible or exactly factory calibration comes back from the
  // mirror with the loaded states, before anything is written.
  const bool lost = status == STORAGE_CALIBRATION_LOST;
  const bool loaded = status == STORAGE_OK || status == STORAGE_RESTORED;
  if ((lost || loaded) && ReadPreferredMirror(loaded, &persistent_data_)) {
    status = STORAGE_RESTORED;
  } else if (lost || (loaded && !chunk_storage_.Usable(persistent_data_))) {
    // One out of range is the module's own, as on stock, unless the mirror
    // holds another record.
    if (!chunk_storage_.ReadSaneCalibration(&persistent_data_)) {
      status = STORAGE_DAMAGED;
    } else if (lost) {
      status = STORAGE_RESTORED;
    }
  }
  // One out of range in the sector isn't erased at power-up: the next save
  // writes what the mirror gave, or rewrites an unreadable State.
  PersistentData stored;
  const bool rewrite = recovery_mode || \
      chunk_storage_.Usable(persistent_data_) || \
      !chunk_storage_.ReadCalibration(&stored);
  if (status == STORAGE_RESTORED) {
    if (recovery_mode) {
      state_ = defaults;
    }
    if (rewrite) {
      chunk_storage_.SavePersistentData();
    }
  }
  
  if (status == STORAGE_DAMAGED) {
    // Neither copy of the calibration is usable: play on the factory values
    // and default settings held in RAM, unfrozen since the stored flag can't
    // be trusted. Only SEED at power-up writes.
    chunk_storage_.Lock();
    state_ = defaults;
    persistent_data_ = factory;
    if (recovery_mode) {
      repair_ = chunk_storage_.Repair()
          ? STORAGE_REPAIR_CALIBRATION_RESET
          : STORAGE_REPAIR_FAILED;
    }
  } else {
    if (recovery_mode && status == STORAGE_OK) {
      state_ = defaults;
      chunk_storage_.Recover(&persistent_data_, &state_);
    }
    // Sanitize settings read from flash.
    CONSTRAIN(state_.media, 0, 3);
    CONSTRAIN(state_.assignable_cv_destination, 0, 3);
    // States that end at an unreadable word would fault stock. A copy a
    // refused write left live is retired.
    if (!recovery_mode && status == STORAGE_OK) {
      const bool unreadable = chunk_storage_.state_unreadable();
      if (rewrite && unreadable) {
        chunk_storage_.RewriteKeepingState();
      } else {
        chunk_storage_.RetireMirrorState(unreadable);
      }
    }
  }
  
  // A new module runs the factory test, unless SEED is held.
  return status != STORAGE_NEW || recovery_mode;
}

/* static */
bool Settings::CalibrationPlausible(
    const PersistentData& data,
    const PersistentData& factory) {
  // Within 25% of the factory values, as FIX_OUTLIER checks.
  for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
    const AdcCalibrationData& c = data.adc_calibration[i];
    const AdcCalibrationData& f = factory.adc_calibration[i];
    // Written so that NaN fails.
    if (!(fabsf(c.scale / f.scale - 1.0f) <= 0.25f) || \
        !(fabsf(c.offset / f.offset - 1.0f) <= 0.25f)) {
      return false;
    }
  }
  return true;
}

/* static */
bool Settings::CalibrationSane(
    const PersistentData& data,
    const PersistentData&) {
  // Stock uses any stored calibration; these values make no CV usable. Read
  // from the bits: flush-to-zero makes a subnormal compare as zero. An offset
  // may be zero, or subnormal, which counts as zero.
  for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
    uint32_t bits[2];
    memcpy(&bits[0], &data.adc_calibration[i].scale, sizeof(uint32_t));
    memcpy(&bits[1], &data.adc_calibration[i].offset, sizeof(uint32_t));
    const uint32_t scale_exponent = (bits[0] >> 23) & 0xff;
    const uint32_t offset_exponent = (bits[1] >> 23) & 0xff;
    if (!scale_exponent || scale_exponent == 0xff || offset_exponent == 0xff) {
      return false;
    }
  }
  return true;
}

bool Settings::ReadPreferredMirror(
    bool calibration_valid, PersistentData* data) {
  const bool implausible = calibration_valid &&
      !CalibrationPlausible(*data, factory_);
  const bool factory_values = calibration_valid &&
      data->SameCalibration(factory_);
  PersistentData mirror;
  if ((!calibration_valid || implausible || factory_values) &&
      chunk_storage_.ReadMirror(&mirror) &&
      CalibrationPlausible(mirror, factory_) &&
      (!factory_values || !mirror.SameCalibration(factory_))) {
    *data = mirror;
    return true;
  }
  return false;
}

bool Settings::ReadPersistentData(PersistentData* data) {
  const bool valid = chunk_storage_.ReadCalibration(data);
  return ReadPreferredMirror(valid, data) ||
      (valid && CalibrationPlausible(*data, factory_)) ||
      chunk_storage_.ReadSaneCalibration(data);
}

bool Settings::SavePersistentData() {
  fill(
      &persistent_data_.padding[0],
      &persistent_data_.padding[sizeof(persistent_data_.padding)],
      0);
  if (!chunk_storage_.Usable(persistent_data_)) {
    RestorePersistentData();
    return false;
  }
  return chunk_storage_.SavePersistentData();
}

void Settings::RestorePersistentData() {
  PersistentData durable;
  if (ReadPersistentData(&durable)) {
    // Masked, so no audio block reads half of one calibration.
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    persistent_data_ = durable;
    __set_PRIMASK(primask);
    // One out of range is already stored: nothing to erase for.
    if (chunk_storage_.Usable(durable)) {
      chunk_storage_.SavePersistentData();
    }
  }
}

bool Settings::SaveState() {
  fill(&state_.padding[0], &state_.padding[sizeof(state_.padding)], 0);
  return chunk_storage_.SaveState();
}

}  // namespace beads
