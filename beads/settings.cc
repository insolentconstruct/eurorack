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

#include "stmlib/system/storage.h"

namespace beads {

using namespace std;

#define FIX_OUTLIER(destination, expected_value) if (fabsf(destination / expected_value - 1.0f) > 0.25f) { destination = expected_value; }
#define FIX_OUTLIER_ABSOLUTE(destination, expected_value) if (fabsf(destination - expected_value) > 0.1f) { destination = expected_value; }

const uint8_t kRecordOffsets[FEATURE_LAST] = {
  0,  // None.
  8,  // Pitch.
  9,  // Reverb.
  10,  // Delay.
  11,  // Processor.
  12,  // Limiter.
  13,  // Frozen.
  14,  // Synth.
  15,  // Attacks.
  16,  // Synth start.
  17,  // Intervals.
  18,  // Width.
  19,  // Diffusion.
  0,  // Monophonic.
  0,  // Trim.
  0,  // Version.
  0,  // Attenuation.
  0,  // Delay cue.
  20,  // Brightness.
  0,  // Live assign.
  0,  // Save freeze.
  21,  // Seed latch.
  0,  // Pitch notch.
  22,  // Time scan.
  0,  // Synth tail.
  0,  // Idle timeout.
  0,  // Seed latch fade.
  0,  // Manual gain.
  0,  // Attack sensitivity.
  0,  // Seed start.
  0,  // Pitch law.
  23,  // Plaits bank.
  0,  // Mix law.
  0,  // Reverb input.
  0,  // Grain stealing.
  0,  // Unity feedback.
  0,  // Delay crossfade.
  0,  // Page preview.
  0,  // First page.
  0,  // Start quality.
  0,  // Gain knob.
  24,  // Resonator.
  27,  // Rings polyphony.
  25,  // Resonator material.
  26,  // Resonator ring.
  0,  // Resonator structure.
  0,  // Resonator brightness.
  0,  // Resonator damping.
  0,  // Resonator position.
  0,  // Resonator amount.
  0,  // Synth level.
  0,  // Output division.
  28,  // Gain ceiling.
  0,  // Manual delay.
  0,  // Reverb decay.
  0,  // Time cv range.
};

bool Settings::Init(bool recovery_mode) {
  return Init(recovery_mode, kProfileBlock);
}

bool Settings::Init(bool recovery_mode,
    const volatile uint8_t* profile_block) {
  options_refused_ = false;
  profile_locked_ = !profile_.Init(profile_block);
  ConfigurePitchScales(&profile_.scale(0), profile_.scale_count(),
      profile_.custom_bank());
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
  fill(&values_[0], &values_[FEATURE_LAST], 0);
  cv_target_ = 0;
  dormant_destination_ = 0;
  saved_destination_ = 0;
  saved_target_ = 0;
  target_held_ = false;
  destination_held_ = record_written_ = false;
  state_found_ = false;
  for (int i = 1; i < FEATURE_LAST; ++i) {
    const ProfileEntry& e = profile_.entry(ProfileFeature(i));
    SetFeatureValue(ProfileFeature(i), e.state == PROFILE_OFF ? 0 : e.value);
  }
  // 1 Bright digital to 4 Scorched cassette; 0 keeps the saved quality.
  const uint8_t start_quality = values_[FEATURE_START_QUALITY];
  if (start_quality) {
    state_.media = 4 - start_quality;
  }
  stored_state_ = state_;
  const State defaults = stored_state_;
  default_state_ = defaults;
  OptionsRecord default_record;
  DefaultRecord(&default_record);
  record_ = default_record;
  // New storage writes the same defaults the first options save would pack.
  amount_overrides_ = 0;
  start_quality_pending_ = false;
  PackRecord();
  const OptionsRecord new_record = record_;
  repair_ = STORAGE_REPAIR_NONE;
  
  Flash::Init();  // Every write checks the supply from here on.
  chunk_storage_.set_calibration_check(
      &CalibrationPlausible, &CalibrationSane, &factory_);
  StorageStatus status = chunk_storage_.Init(
      &persistent_data_, &stored_state_, &record_, profile_locked_);
  saved_destination_ = stored_state_.assignable_cv_destination;
  // Bytes 10-23 are written as zero, as stock writes them, from the boot on.
  fill(&stored_state_.padding[0],
      &stored_state_.padding[sizeof(stored_state_.padding)], 0);
  // Another version's record, or none, gives the profile's defaults.
  const bool record_valid = chunk_storage_.record_found() && \
      record_.version == kOptionsRecordVersion;
  if (!record_valid) {
    record_ = status == STORAGE_NEW ? new_record : default_record;
  }
  stored_record_ = record_;
  record_durable_ = record_valid;
  record_written_ = record_valid;  // Another version's routes nothing.
  if (!chunk_storage_.record_found()) {
    stored_record_.version = 0;  // The first save writes one.
  }
  const bool new_profile = !record_valid || \
      stored_record_.profile_identity != profile_.identity();
  bool start_quality_unsaved = new_profile && start_quality && \
      stored_state_.media != 4 - start_quality;
  if (recovery_mode && !profile_locked_) {
    record_ = default_record;  // SEED at power-up resets the options.
  }
  if (start_quality_unsaved &&
      record_.profile_identity == profile_.identity()) {
    record_.profile_identity = ~profile_.identity();
  }
  
  // Restore the module's calibration before writing; keep loaded states.
  // A worse calibration must never replace the mirror, and a module's own
  // calibration never reads as exactly the factory values.
  const bool lost = status == STORAGE_CALIBRATION_LOST;
  const bool loaded = status == STORAGE_OK || status == STORAGE_RESTORED;
  const bool implausible = loaded && \
      !CalibrationPlausible(persistent_data_, factory);
  const bool factory_values = loaded && \
      !memcmp(persistent_data_.adc_calibration, factory.adc_calibration,
          sizeof(factory.adc_calibration));
  PersistentData mirror;
  if ((lost || implausible || factory_values) && \
      chunk_storage_.ReadMirror(&mirror) && \
      CalibrationPlausible(mirror, factory) && \
      (!factory_values || memcmp(mirror.adc_calibration,
          factory.adc_calibration, sizeof(mirror.adc_calibration)))) {
    persistent_data_ = mirror;
    status = STORAGE_RESTORED;
  } else if (lost || implausible) {
    // One out of range is the module's own, as on stock, unless the mirror
    // holds another.
    if (!chunk_storage_.ReadSaneCalibration(&persistent_data_)) {
      status = STORAGE_DAMAGED;
    } else if (lost) {
      status = STORAGE_RESTORED;
    }
  }
  // Power-up erases nothing beside one out of range in the sector: the next
  // save finishes what a cut left.
  const bool deferred = !recovery_mode && status != STORAGE_DAMAGED && \
      !CalibrationPlausible(persistent_data_, factory) && \
      chunk_storage_.sector_calibrated();
  // SEED at power-up first drops a target the saved destination masks; the
  // State stays until the drop is saved.
  const bool resetting = recovery_mode && !profile_locked_ && \
      (status == STORAGE_OK || status == STORAGE_RESTORED);
  const bool masked = resetting && stored_record_.cv_target && \
      stored_state_.assignable_cv_destination && !DropTarget();
  if (resetting && !masked) {
    stored_state_ = defaults;
  }
  if (deferred && (status == STORAGE_RESTORED ||
      chunk_storage_.state_pending() || chunk_storage_.state_unreadable())) {
    chunk_storage_.DeferRewrite();
  }
  const bool restored = status == STORAGE_RESTORED && !deferred && \
      chunk_storage_.RestorePersistentData();
  if (restored && start_quality && stored_state_.media == 4 - start_quality) {
    start_quality_unsaved = false;
  }
  
  if (status == STORAGE_DAMAGED) {
    // No usable calibration: play on factory values and default settings,
    // unfrozen, in RAM only. Only SEED at power-up writes.
    chunk_storage_.Lock();
    stored_state_ = defaults;
    record_ = stored_record_ = default_record;
    record_durable_ = record_written_ = false;  // No saved options are in use.
    if (start_quality_unsaved) {
      record_.profile_identity = ~profile_.identity();
    }
    persistent_data_ = factory;
    if (recovery_mode) {
      repair_ = chunk_storage_.Repair()
          ? STORAGE_REPAIR_CALIBRATION_RESET
          : STORAGE_REPAIR_FAILED;
      if (repair_ == STORAGE_REPAIR_CALIBRATION_RESET) {
        start_quality_unsaved = false;
      }
    }
  } else {
    if (resetting && !masked && status == STORAGE_OK) {
      if (ResetState()) {
        start_quality_unsaved = false;
      }
    }
  }
  // A drop refused, as before a calibration restore, is retried; the reset
  // State follows it, else waits in RAM behind the saved destination.
  if (masked) {
    const uint8_t destination = stored_state_.assignable_cv_destination;
    stored_state_ = defaults;
    if (!DropTarget()) {
      stored_state_.assignable_cv_destination = destination;
    } else if (status == STORAGE_RESTORED ? chunk_storage_.SaveState()
        : ResetState()) {
      // A restored sector has room to append; else the reset rewrites it.
      start_quality_unsaved = false;
    }
  }
  NoteState(false);
  // Sanitize settings read from flash.
  state_ = masked ? defaults : stored_state_;
  LoadOptions();
  CONSTRAIN(state_.media, 0, 3);
  CONSTRAIN(state_.assignable_cv_destination, 0, 3);
  // A destination saved over a target is newer: another firmware's, or a cut
  // before the State that clears it.
  if (state_.assignable_cv_destination) {
    cv_target_ = dormant_destination_ = 0;
  }

  NormalizeOptions();
  ApplyProfile();
  // SEED at power-up has yet to save its options: assume the saved target
  // unless the profile makes it dormant.
  const uint8_t target = saved_destination_ ? 0 : stored_record_.cv_target;
  saved_target_ = !recovery_mode ? cv_target_
      : (target == 1 && profile_.adjustable(FEATURE_WIDTH)) ||
          (target == 2 && profile_.adjustable(FEATURE_DIFFUSION)) ? target : 0;
  // A newly installed profile starts in its quality once; a frozen recording
  // returning from flash keeps the quality it was made in.
  const bool restores = state_.frozen && !state_.disable_autosave && \
      processor_mode() == PROCESSOR_GRANULAR;
  start_quality_pending_ = false;
  if (new_profile && start_quality && !restores) {
    state_.media = 4 - start_quality;
    start_quality_pending_ = start_quality_unsaved ||
        state_.media != stored_state_.media;
  }
  if (recovery_mode && !profile_locked_) {
    SaveOptions();
  }
  // A rewrite or options a power cut left in sector 14 or 13 complete, once
  // the calibration is chosen, as does a sector that would fault stock.
  if (!recovery_mode && !deferred && status != STORAGE_RESTORED &&
      (chunk_storage_.state_pending() ||
          (chunk_storage_.state_unreadable() && !Flash::SupplyLow()))) {
    chunk_storage_.RestorePersistentData();
  }
  if (!deferred && chunk_storage_.staging_needed() &&
      !chunk_storage_.staged_slot_torn()) {
    SaveOptions();
  }
  if (!state_.gain) {
    state_.gain = DefaultGain();
  }
  CheckRecord();  // Boot's own rewrites, as any storage write.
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

bool Settings::SavePersistentData() {
  if (!CalibrationPlausible(persistent_data_, factory_)) {
    PersistentData durable;
    if (ReadPersistentData(&durable)) {
      persistent_data_ = durable;
    }
    return false;
  }
  fill(
      &persistent_data_.padding[0],
      &persistent_data_.padding[sizeof(persistent_data_.padding)],
      0);
  PackRecord();
  PackState();
  const bool held = target_held_;
  const bool saved = chunk_storage_.SavePersistentData();
  NoteState(false);
  CheckRecord();
  if (held) {
    SaveOptions();  // The options the held record stood in for.
  }
  if (saved && start_quality_pending_) {
    start_quality_pending_ = false;
    SaveOptions();
  }
  return saved;
}

// After any storage write, what boot would load decides: the record in RAM
// is saved, or a saved one was lost and the options are refused.
void Settings::CheckRecord() {
  if (chunk_storage_.Loads(record_)) {
    NoteRecord();
    if (!start_quality_pending_) {
      options_refused_ = TargetMismatch();
    }
  } else if (record_durable_ && !chunk_storage_.Loads(stored_record_)) {
    record_durable_ = false;
    options_refused_ = true;
    stored_record_.version = 0;  // The next options save writes it again.
  }
}

// The options in RAM are the record boot loads, the start quality's pending
// profile identity aside.
bool Settings::OptionsKept() {
  PackRecord();
  OptionsRecord kept = record_;
  kept.profile_identity = stored_record_.profile_identity;
  return BootLoads(kept);
}

bool Settings::ReadPersistentData(PersistentData* data) {
  if (!chunk_storage_.ReadPersistentData(data)) {
    return false;
  }
  PersistentData mirror;
  if (!memcmp(data->adc_calibration, factory_.adc_calibration,
          sizeof(data->adc_calibration)) &&
      chunk_storage_.ReadMirror(&mirror) &&
      CalibrationPlausible(mirror, factory_) &&
      memcmp(mirror.adc_calibration, factory_.adc_calibration,
          sizeof(mirror.adc_calibration))) {
    *data = mirror;
  }
  return true;
}

void Settings::NormalizeOptions() {
  // Masked, so an [M] edit in SysTick can't land between the read and stores.
  const uint32_t primask = __get_PRIMASK();
  __disable_irq();
  // One store, so the audio interrupt never sees the target cleared.
  cv_target_ = width_assigned() && stereo_width() &&
      profile_.adjustable(FEATURE_WIDTH) ? 1
      : (diffusion_assigned() && diffusion_assignable() &&
          profile_.adjustable(FEATURE_DIFFUSION) ? 2 : 0);
  if (cv_target_) {
    state_.assignable_cv_destination = 0;
  }
  __set_PRIMASK(primask);
}

// A target the saved destination masks, or one cleared but still saved:
// boot routes ASSIGN otherwise than RAM does.
bool Settings::TargetMismatch() const {
  return (cv_target_ && saved_destination_) || target_held_ || \
      destination_held_;
}

// Boot loads these options, a target the saved destination masks aside.
bool Settings::BootLoads(OptionsRecord record) {
  if (TargetMismatch()) {
    return false;
  }
  if (chunk_storage_.Loads(record)) {
    return true;
  }
  record.cv_target = stored_record_.cv_target;
  return !cv_target_ && (saved_destination_ || !saved_target_) && \
      chunk_storage_.Loads(record);
}

// The State the next boot runs with, as Init sanitizes it. An automatic gain
// is saved even where the profile starts boot in manual gain.
State Settings::BootState() const {
  State boot = state_found_ ? saved_state_ : default_state_;
  CONSTRAIN(boot.media, 0, 3);
  CONSTRAIN(boot.assignable_cv_destination, 0, 3);
  if (!boot.gain && state_.gain) {
    boot.gain = DefaultGain();
  }
  const uint8_t start_quality = values_[FEATURE_START_QUALITY];
  const bool new_profile = !record_durable_ || \
      stored_record_.profile_identity != profile_.identity();
  const bool restores = boot.frozen && !boot.disable_autosave && \
      processor_mode() == PROCESSOR_GRANULAR;
  if (new_profile && start_quality && !restores) {
    boot.media = 4 - start_quality;
  }
  return boot;
}

// Boot runs with the State RAM holds; boot ignores bytes 10-23.
bool Settings::StateKept() const {
  const State boot = BootState();
  State ram = state_;
  if (!profile_.adjustable(FEATURE_MONOPHONIC)) {
    ram.monophonic_mode = boot.monophonic_mode;
  }
  return !memcmp(&boot, &ram, offsetof(State, padding));
}

// Boot loads each saved option RAM holds, and routes ASSIGN to its target.
bool Settings::RecordKept() const {
  if (record_written_ && !record_durable_) {
    return false;  // A saved record was lost: boot loads another.
  }
  for (int i = 1; i < FEATURE_LAST; ++i) {
    const ProfileFeature feature = ProfileFeature(i);
    if (kRecordOffsets[i] && feature != FEATURE_MONOPHONIC && \
        profile_.adjustable(feature) && \
        RecordValue(stored_record_, feature) != values_[i]) {
      return false;
    }
  }
  uint8_t target = BootState().assignable_cv_destination ? 0
      : stored_record_.cv_target;
  if ((target == 1 && (!profile_.adjustable(FEATURE_WIDTH) || \
          !RecordValue(stored_record_, FEATURE_WIDTH))) || \
      (target == 2 && (!profile_.adjustable(FEATURE_DIFFUSION) || \
          RecordValue(stored_record_, FEATURE_DIFFUSION) <= 1))) {
    target = 0;
  }
  return target == cv_target_;
}

// After a State save: the State boot loads.
void Settings::NoteState(bool saved) {
  if (saved) {
    saved_state_ = stored_state_;
    state_found_ = true;
  } else if (!chunk_storage_.storage_damaged()) {
    state_found_ = chunk_storage_.ReadState(&saved_state_);
  }
  if (state_found_) {
    saved_destination_ = saved_state_.assignable_cv_destination;
  }
}

// SEED's State: appended to a settings sector this boot already rewrote,
// as a drop's compaction does, else written by a rewrite of its own.
bool Settings::ResetState() {
  return chunk_storage_.TakeSectorRewritten() ? chunk_storage_.SaveState()
      : chunk_storage_.Recover(&persistent_data_, &stored_state_);
}

// The saved options without their CV target.
bool Settings::DropTarget() {
  const OptionsRecord kept = record_;
  record_ = stored_record_;
  record_.cv_target = 0;
  const bool saved = chunk_storage_.SaveRecord();
  if (saved) {
    stored_record_ = record_;
    saved_target_ = 0;
  }
  record_ = kept;
  return saved;
}

// The record in RAM is saved; one packed from RAM routes by its target.
void Settings::NoteRecord() {
  stored_record_ = record_;
  record_durable_ = record_written_ = true;
  if (!target_held_ && record_.cv_target == cv_target_) {
    saved_target_ = cv_target_;
  }
}

// Usually write options first, then append the stock State. A cleared
// target stays in the record until the State routes ASSIGN elsewhere.
bool Settings::SaveState() {
  NormalizeOptions();
  ApplyProfile();
  // State first, unless the record must change its target before the saved
  // destination goes.
  const bool unmasks = saved_destination_ && \
      !state_.assignable_cv_destination && \
      (cv_target_ || stored_record_.cv_target);
  if (start_quality_pending_ && !unmasks) {
    PackState();
    const bool saved = chunk_storage_.SaveState();
    NoteState(saved);
    CheckRecord();
    if (!saved) {
      // The options wait for the start quality: lost unless boot loads them.
      options_refused_ = !OptionsKept();
      return false;
    }
    start_quality_pending_ = false;
    SaveOptions();
    return true;
  }
  SaveOptions();
  PackState();
  const bool held = target_held_;
  bool skipped_for_low_supply = false;
  chunk_storage_.set_record_follows(held);  // One erase for both.
  const bool saved = chunk_storage_.SaveState(&skipped_for_low_supply);
  chunk_storage_.set_record_follows(false);
  // A State save refused before touching flash cannot change what boot loads.
  if (!skipped_for_low_supply) {
    NoteState(saved);
    CheckRecord();
  }
  options_refused_ = options_refused_ || destination_held_;
  if (held) {
    SaveOptions();
  }
  return saved;
}

bool Settings::SaveOptions() {
  NormalizeOptions();
  ApplyProfile();
  // Make the start quality durable before recording the new profile identity.
  if (start_quality_pending_) {
    const uint8_t media = stored_state_.media;
    stored_state_.media = state_.media;
    const bool saved = chunk_storage_.SaveState();
    NoteState(saved);
    CheckRecord();
    if (!saved) {
      stored_state_.media = media;
      options_refused_ = !OptionsKept();
      return false;
    }
    start_quality_pending_ = false;
  }
  PackRecord();
  if (chunk_storage_.rewrite_deferred()) {
    // The State boot loads, not an edit an earlier save was refused.
    stored_state_ = state_found_ ? saved_state_ : default_state_;
    fill(&stored_state_.padding[0],
        &stored_state_.padding[sizeof(stored_state_.padding)], 0);
    chunk_storage_.FinishRewrite(chunk_storage_.record_pending() ||
        memcmp(&record_, &stored_record_, sizeof(OptionsRecord)));
    NoteState(false);
    CheckRecord();  // A compaction saves the record as well.
  }
  if (chunk_storage_.record_pending() ||
      memcmp(&record_, &stored_record_, sizeof(OptionsRecord))) {
    // A refused write of the record boot already loads still saved it.
    if (!chunk_storage_.SaveRecord() && !chunk_storage_.Loads(record_)) {
      CheckRecord();  // A torn compaction may have lost the saved record.
      options_refused_ = !BootLoads(record_);
      return !options_refused_;
    }
    NoteRecord();
  }
  options_refused_ = TargetMismatch();
  if (options_refused_) {
    return false;
  }
  return true;
}

uint8_t Settings::Sanitized(ProfileFeature feature, uint8_t value) const {
  const FeatureDefinition& d = kFeatureDefinitions[feature];
  if (feature == FEATURE_PITCH) {
    return value <= kMaxPitchScaleId && profile_.HasScale(value) ? value : 0;
  }
  return d.values && value >= d.values ? 0 : value;
}

void Settings::SetFeatureValue(ProfileFeature feature, uint8_t value) {
  if (feature == FEATURE_MONOPHONIC) {
    state_.monophonic_mode = value;  // Stock's byte, as stock reads it.
    return;
  }
  values_[feature] = Sanitized(feature, value);
  led_features_ = values_[FEATURE_VERSION] ||
      values_[FEATURE_DELAY_CUE] ||
      values_[FEATURE_BRIGHTNESS] ||
      values_[FEATURE_LIVE_ASSIGN] ||
      values_[FEATURE_PITCH_NOTCH];
}

void Settings::ApplyProfile() {
  for (int i = 1; i < FEATURE_LAST; ++i) {
    const ProfileFeature feature = ProfileFeature(i);
    const ProfileEntry& e = profile_.entry(feature);
    if (e.state != PROFILE_ADJUSTABLE) {
      const uint8_t value = e.state == PROFILE_FIXED ? e.value
          : feature == FEATURE_DIFFUSION ? 1 : 0;
      SetFeatureValue(feature, value);
    }
  }
}

void Settings::DefaultRecord(OptionsRecord* record) const {
  memset(record, 0xff, sizeof(OptionsRecord));
  record->version = kOptionsRecordVersion;
  record->cv_target = 0;
  record->profile_identity = profile_.identity();
  uint8_t* bytes = reinterpret_cast<uint8_t*>(record);
  bytes[kRecordOffsets[FEATURE_WIDTH]] = profile_.entry(FEATURE_WIDTH).value;
  bytes[kRecordOffsets[FEATURE_DIFFUSION]] =
      profile_.entry(FEATURE_DIFFUSION).value;
}

// Earlier records can identify edits only while their profile still matches.
uint8_t Settings::RecordOverrides(const OptionsRecord& record) const {
  const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&record);
  if (record.amount_overrides != 0xff) {
    return record.amount_overrides;
  }
  uint8_t overrides = 0;
  if (record.profile_identity == profile_.identity()) {
    if (bytes[kRecordOffsets[FEATURE_WIDTH]] !=
        profile_.entry(FEATURE_WIDTH).value) {
      overrides |= OptionsRecord::WIDTH_OVERRIDE;
    }
    if (bytes[kRecordOffsets[FEATURE_DIFFUSION]] !=
        profile_.entry(FEATURE_DIFFUSION).value) {
      overrides |= OptionsRecord::DIFFUSION_OVERRIDE;
    }
  }
  return overrides;
}

// The value boot gives a feature from a record.
uint8_t Settings::RecordValue(
    const OptionsRecord& record, ProfileFeature feature) const {
  const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&record);
  const uint8_t offset = kRecordOffsets[feature];
  uint8_t value = profile_.entry(feature).value;
  if (feature == FEATURE_WIDTH || feature == FEATURE_DIFFUSION) {
    const uint8_t override = feature == FEATURE_WIDTH
        ? OptionsRecord::WIDTH_OVERRIDE : OptionsRecord::DIFFUSION_OVERRIDE;
    if (RecordOverrides(record) & override) {
      value = bytes[offset];
    }
  } else if (offset &&
#ifdef PLAITS_BLOBS
      // A saved bank past this profile's banks takes its start bank.
      bytes[offset] < profile_.Values(feature)) {
#else
      bytes[offset] < kFeatureDefinitions[feature].values) {
#endif  // PLAITS_BLOBS
    value = bytes[offset];  // A byte past the values is not set.
  }
  return Sanitized(feature, value);
}

void Settings::LoadOptions() {
  amount_overrides_ = RecordOverrides(record_);
  for (int i = 1; i < FEATURE_LAST; ++i) {
    const ProfileFeature feature = ProfileFeature(i);
    // Stock State keeps the monophonic mode.
    SetFeatureValue(feature, feature == FEATURE_MONOPHONIC
        ? state_.monophonic_mode : RecordValue(record_, feature));
  }
  cv_target_ = dormant_destination_ = record_.cv_target;
}

void Settings::PackRecord() {
  record_.amount_overrides = amount_overrides_;
  uint8_t* bytes = reinterpret_cast<uint8_t*>(&record_);
  for (int i = 1; i < FEATURE_LAST; ++i) {
    const uint8_t offset = kRecordOffsets[i];
    if (offset && profile_.adjustable(ProfileFeature(i))) {
      const ProfileFeature feature = ProfileFeature(i);
      const uint8_t value = FeatureValue(feature);
      bytes[offset] = value;
      if (value != profile_.entry(feature).value) {
        if (feature == FEATURE_WIDTH) {
          record_.amount_overrides |= OptionsRecord::WIDTH_OVERRIDE;
        } else if (feature == FEATURE_DIFFUSION) {
          record_.amount_overrides |= OptionsRecord::DIFFUSION_OVERRIDE;
        }
      }
    }
  }
  // A record with no override stores the named profile's defaults.
  if (!(record_.amount_overrides & OptionsRecord::WIDTH_OVERRIDE)) {
    bytes[kRecordOffsets[FEATURE_WIDTH]] = profile_.entry(FEATURE_WIDTH).value;
  }
  if (!(record_.amount_overrides & OptionsRecord::DIFFUSION_OVERRIDE)) {
    bytes[kRecordOffsets[FEATURE_DIFFUSION]] =
        profile_.entry(FEATURE_DIFFUSION).value;
  }
  if (!record_.amount_overrides) {
    record_.amount_overrides = 0xff;
  }
  record_.version = kOptionsRecordVersion;
  if (!start_quality_pending_) {
    record_.profile_identity = profile_.identity();
  }
  // Any new CV assignment replaces the dormant one.
  if (cv_target_ || state_.assignable_cv_destination) {
    dormant_destination_ = 0;
  }
  record_.cv_target = \
      (dormant_destination_ == 1 && !profile_.adjustable(FEATURE_WIDTH)) ||
      (dormant_destination_ == 2 && !profile_.adjustable(FEATURE_DIFFUSION))
      ? dormant_destination_ : cv_target_;
  // A cleared target keeps the saved options until the State routes ASSIGN
  // elsewhere.
  target_held_ = !record_.cv_target && saved_target_ && \
      state_.assignable_cv_destination && !saved_destination_;
  if (target_held_) {
    record_ = stored_record_;
  }
}

// As stock writes it; a monophonic mode the profile fixes stays dormant.
void Settings::PackState() {
  const uint8_t mono = stored_state_.monophonic_mode;
  stored_state_ = state_;
  if (!profile_.adjustable(FEATURE_MONOPHONIC)) {
    stored_state_.monophonic_mode = mono;
  }
  // The saved destination keeps masking a saved target RAM no longer has.
  destination_held_ = !state_.assignable_cv_destination && \
      saved_destination_ && !chunk_storage_.Loads(record_) && \
      (record_durable_ ? stored_record_.cv_target != record_.cv_target
          : record_written_);
  if (destination_held_) {
    stored_state_.assignable_cv_destination = saved_destination_;
  }
}

// Blank gain starts automatic, or at unity manual gain.
uint8_t Settings::DefaultGain() const {
  if (!values_[FEATURE_MANUAL_GAIN]) {
    return 0;
  }
  return values_[FEATURE_ATTENUATION] ? 128 : 1;
}

}  // namespace beads
