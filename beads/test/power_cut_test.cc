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
// Check every interrupted erase and program for recoverable settings,
// repeated boot, successful resave and stock storage compatibility.

#include "beads/test/storage_fixtures.h"

const PersistentData kOld = Calibration(0.07f);
const PersistentData kNew = Calibration(-0.06f);
const uint32_t kBank = 0x08100000;
const uint32_t kBankSize = 0x100000;
const int kTears = 4;

static uint8_t image[kBankSize];

void SaveImage() {
  CHECK(TestFlash().num_damaged == 0);
  Peek(image, kBank, kBankSize);
}

void RestoreImage() {
  Wipe();
  Poke(kBank, image, kBankSize);
}

bool SameValues(const Settings& a, const Settings& b) {
  return !memcmp(&a.state(), &b.state(), sizeof(State)) && \
      SameOptions(a, Of(b)) && \
      SameCalibration(a, b.persistent_data());
}

// The ASSIGN routing as a whole: target, destination and custom amounts.
bool SameAssignment(const Settings& s, const Saved& saved) {
  const State& state = s.state();
  return s.cv_target_ == saved.cv_target && \
      state.assignable_cv_destination == \
          saved.state.assignable_cv_destination && \
      (state.assignable_cv_destination != 3 || \
          !memcmp(state.assignable_cv_amount, saved.state.assignable_cv_amount,
              sizeof(state.assignable_cv_amount)));
}

// [A]'s cue: a reboot loses the options, or routes ASSIGN otherwise because
// the saved record's target differs from the module's.
bool CueDue(const Settings& s, const Settings& booted) {
  return !SameOptions(booted, Of(s)) || (!SameAssignment(booted, Of(s)) &&
      booted.stored_record_.cv_target != s.cv_target_);
}

// A reboot runs with other settings than the module: its State, a saved
// option, or the CV target.
bool BootDiffers(const Settings& s, const Settings& booted) {
  State ram = s.state();
  if (!s.profile_.adjustable(FEATURE_MONOPHONIC)) {
    ram.monophonic_mode = booted.state().monophonic_mode;
  }
  if (!ram.gain && !booted.stored_state_.gain) {
    ram.gain = booted.state().gain;  // Automatic, saved: boot may set manual.
  }
  bool differs = memcmp(&ram, &booted.state(), offsetof(State, padding)) || \
      s.cv_target_ != booted.cv_target_;
  for (int i = 1; i < FEATURE_LAST; ++i) {
    const ProfileFeature feature = ProfileFeature(i);
    differs = differs || (kRecordOffsets[i] && \
        feature != FEATURE_MONOPHONIC && s.profile_.adjustable(feature) && \
        s.values_[i] != booted.values_[i]);
  }
  return differs;
}

struct Scenario {
  const char* name;
  void (*prepare)();
  // Called on a booted Settings; with boot set, Init is the operation.
  void (*act)(Settings* s);
  bool boot;
};

void Boot(Settings* s) {
  CHECK(s->Init(false));
}

// After the cut: old or new values, stable, and every later step clean. The
// cut module's [A] blinks exactly when a reboot loses its options.
void CheckAfterCut(const Settings& cut_module,
    const Saved& old_values, const Saved& new_values,
    const PersistentData& old_cal, const PersistentData& new_cal,
    const char* name, int cut, int tear) {
  Settings b;
  const bool booted = b.Init(false);
  if (!CHECK(cut_module.options_refused() == CueDue(cut_module, b))) {
    printf("  %s: cut %d tear %d: refused %d, options kept %d\n", name, cut,
        tear, cut_module.options_refused(),
        SameOptions(b, Of(cut_module)));
  }
  // [A] blinks exactly when the reboot runs with other settings.
  if (!CHECK(cut_module.unsaved() == BootDiffers(cut_module, b))) {
    printf("  %s: cut %d tear %d: cue %d\n", name, cut, tear,
        cut_module.unsaved());
  }
  const bool ok = booted && !b.write_locked() && \
      (SameCalibration(b, old_cal) || SameCalibration(b, new_cal)) && \
      (SameState(b, old_values) || SameState(b, new_values)) && \
      (SameOptions(b, old_values) || SameOptions(b, new_values)) && \
      (SameAssignment(b, old_values) || SameAssignment(b, new_values));
  if (!CHECK(ok)) {
    printf("  %s: cut %d tear %d: booted %d locked %d cal %d/%d "
        "state %d/%d options %d/%d assignment %d/%d media %d gain %d\n",
        name, cut, tear, booted, b.write_locked(),
        SameCalibration(b, old_cal), SameCalibration(b, new_cal),
        SameState(b, old_values), SameState(b, new_values),
        SameOptions(b, old_values), SameOptions(b, new_values),
        SameAssignment(b, old_values), SameAssignment(b, new_values),
        b.state().media, b.state().gain);
    return;
  }
  // The boot completed what the cut left pending.
  CHECK(!b.chunk_storage_.state_pending());
  // The boot's own writes kept a calibration in flash.
  CHECK(HoldsCalibration(kSector, old_cal) ||
      HoldsCalibration(kMirror, old_cal) ||
      HoldsCalibration(kSector, new_cal) ||
      HoldsCalibration(kMirror, new_cal));
  Settings again;
  CHECK(again.Init(false) && SameValues(again, b));

  const int failures = test_checker.failures();
  // The next save is durable.
  again.set_pitch_scale(PITCH_SCALE_PELOG);
  again.mutable_state()->gain = 99;
  again.SaveState();
  Settings saved;
  CHECK(saved.Init(false) && !saved.write_locked());
  CHECK(saved.pitch_scale() == PITCH_SCALE_PELOG);
  CHECK(saved.state().gain == 99);

  // Stock loads the settings sector, appends, and this firmware reads it.
  PersistentData d;
  State st;
  memset(&d, 0, sizeof(d));
  memset(&st, 0, sizeof(st));
  StockStorage stock;
  CHECK(stock.Init(&d, &st));
  CHECK(!memcmp(d.adc_calibration, saved.persistent_data().adc_calibration,
      sizeof(d.adc_calibration)));
  CHECK(!memcmp(&st, &saved.state(), sizeof(State)));
  st.gain = 7;
  stock.SaveState();
  Settings returned;
  CHECK(returned.Init(false) && returned.state().gain == 7);
  CHECK(returned.pitch_scale() == PITCH_SCALE_PELOG);

  // A stock recalibration over it: this firmware takes it and keeps the
  // options.
  memset(&d, 0, sizeof(d));
  StockStorage recalibrating;
  CHECK(recalibrating.Init(&d, &st));
  const PersistentData stock_cal = Calibration(0.03f);
  memcpy(d.adc_calibration, stock_cal.adc_calibration,
      sizeof(d.adc_calibration));
  memset(d.padding, 0, sizeof(d.padding));
  recalibrating.SavePersistentData();
  Settings after_stock;
  CHECK(after_stock.Init(false) && !after_stock.write_locked());
  CHECK(SameCalibration(after_stock, stock_cal));
  CHECK(after_stock.state().gain == 7);
  CHECK(after_stock.pitch_scale() == PITCH_SCALE_PELOG);
  if (test_checker.failures() != failures) {
    printf("  %s: after cut %d tear %d\n", name, cut, tear);
  }
}

void Run(const Scenario& scenario) {
  scenario.prepare();
  SaveImage();

  // Fault-free: the old and new values, and the operations to cut.
  RestoreImage();
  Settings s;
  if (!scenario.boot) {
    Boot(&s);
  }
  Settings before;
  Wipe();
  Poke(kBank, image, kBankSize);
  TestFlashBudget() = 0;  // Read only.
  before.Init(false);
  TestFlashBudget() = -1;
  const Saved old_values = Of(before);
  const PersistentData old_cal = before.persistent_data();
  RestoreImage();
  if (!scenario.boot) {
    Boot(&s);
  }
  const uint32_t operations = test_writes + TestFlashErases();
  scenario.act(&s);
  const int count = int(test_writes + TestFlashErases() - operations);
  Settings after;
  CHECK(after.Init(false));
  CHECK(!s.options_refused() && SameOptions(after, Of(s)));
  const Saved new_values = Of(after);
  const PersistentData new_cal = after.persistent_data();
  printf("  %d operations\n", count);

  for (int cut = 0; cut <= count; ++cut) {
    for (int tear = 0; tear < (cut < count ? kTears : 1); ++tear) {
      RestoreImage();
      Settings t;
      if (!scenario.boot) {
        Boot(&t);
      }
      Keep(old_cal, new_cal);
      TestFlashBudget() = cut;
      TestFlashTear() = tear;
      scenario.act(&t);
      TestFlashBudget() = -1;
      TestFlashTear() = 0;
      if (!CHECK(Release())) {
        printf("  %s: cut %d tear %d lost the calibration\n",
            scenario.name, cut, tear);
      }
      CheckAfterCut(t, old_values, new_values, old_cal, new_cal,
          scenario.name, cut, tear);
    }
  }
}

// A module in use: calibration, saves, options in the journal.
void PrepareInUse() {
  Setup(kOld, 6);
  Settings s;
  CHECK(s.Init(false));
  s.set_pitch_scale(PITCH_SCALE_MINOR);
  s.set_clouds_style(true);
  s.SaveState();
}

// The settings sector full: the next State save rewrites it.
void PrepareRollover() {
  PrepareInUse();
  Settings s;
  CHECK(s.Init(false));
  int i = 0;
  while (s.chunk_storage_.next_state_chunk_index_ <= kStateChunks) {
    s.mutable_state()->gain = uint8_t(++i);
    s.SaveState();
  }
}

void ActRollover(Settings* s) {
  s->mutable_state()->media = (s->state().media + 1) & 3;
  s->SaveState();
}

// The journal down to its reserved slots: the next options save compacts.
void PrepareCompaction() {
  PrepareInUse();
  Settings s;
  CHECK(s.Init(false));
  FillJournal(&s);
  CHECK(s.chunk_storage_.next_record_index_ + kReservedSlots ==
      s.chunk_storage_.copy_end_);
}

void ActOptions(Settings* s) {
  s->set_output_limiter_mode(OUTPUT_LIMITER_OFF);
  s->set_pitch_scale(PITCH_SCALE_SHRI);
  s->SaveOptions();
}

void ActRecalibrate(Settings* s) {
  memcpy(s->mutable_persistent_data()->adc_calibration,
      kNew.adc_calibration, sizeof(kNew.adc_calibration));
  s->SavePersistentData();
}

// #317: the settings sector blank, its restore at boot failed.
void PrepareMirrorOnly() {
  PrepareInUse();
  Blank(kSector, kSectorSize);
}

void BootFailingRestore(Settings* s) {
  const int budget = TestFlashBudget();
  TestFlashBudget() = 0;
  CHECK(s->Init(false));
  TestFlashBudget() = budget;
}

void ActMirrorOnlyRecalibrate(Settings* s) {
  BootFailingRestore(s);
  ActRecalibrate(s);
}

// A rollover cut right after its erase: the boot restores the State from
// the copy.
State cut_rollover_state;

void PrepareCutRollover() {
  PrepareRollover();
  {
    Settings s;
    CHECK(s.Init(false));
    cut_rollover_state = s.state();
    cut_rollover_state.media = (cut_rollover_state.media + 1) & 3;
  }
  SaveImage();
  for (int budget = 1; budget < 16; ++budget) {
    RestoreImage();
    Settings s;
    CHECK(s.Init(false));
    TestFlashBudget() = budget;
    ActRollover(&s);
    TestFlashBudget() = -1;
    if (Flash::IsBlank(kSector, kSectorSize)) {
      return;
    }
  }
  CHECK(false);
}

void ActBoot(Settings* s) {
  s->Init(false);
}

// RC1's layout: no trailers, a journal of 2,046 records with no free slot.
void PrepareFullEarlierJournal() {
  Wipe();
  PokeChunk(kSector, PersistentData::tag, &kOld, sizeof(kOld));
  State state;
  Settings defaults;
  TestFlashBudget() = 0;
  defaults.Init(false);
  TestFlashBudget() = -1;
  state = defaults.state();
  state.gain = 0;
  for (int i = 1; i <= 7; ++i) {
    state.media = i & 3;
    PokeChunk(StateChunk(i), State::tag, &state, sizeof(state));
  }
  PokeChunk(kMirror, PersistentData::tag, &kOld, sizeof(kOld));
  OptionsRecord record = defaults.record_;
  for (int i = 1; i <= kRecordSlots; ++i) {
    record.values[0] = uint8_t(1 + i % 9);
    PokeChunk(RecordChunk(i), OptionsRecord::tag, &record, sizeof(record));
  }
}

// A stock recalibration left the copy sector's calibration stale: an options
// save stages its record, then erases that sector.
void PrepareStaleMirror() {
  PrepareInUse();
  PokeChunk(kSector, PersistentData::tag, &kNew, sizeof(kNew));
}

// That save cut right after the staging, then the boot puts the record
// back, cut at each step too.
void PrepareCutStaging() {
  PrepareStaleMirror();
  SaveImage();
  for (int budget = 1; budget < 16; ++budget) {
    RestoreImage();
    Settings s;
    CHECK(s.Init(false));
    TestFlashBudget() = budget;
    ActOptions(&s);
    TestFlashBudget() = -1;
    if (s.chunk_storage_.staged_slot_) {
      return;
    }
  }
  CHECK(false);
}

// If the first recalibration record tears, boot must preserve the only
// copy of the measured calibration in the mirror.
void PrepareFactoryRecalibrationTorn() {
  Wipe();
  {
    Settings s;
    s.Init(false);
    s.set_pitch_scale(PITCH_SCALE_MINOR);
    s.SaveOptions();
  }
  SaveImage();
  for (int budget = 1; budget < 40; ++budget) {
    RestoreImage();
    Settings s;
    CHECK(s.Init(false));
    memcpy(s.mutable_persistent_data()->adc_calibration, kNew.adc_calibration,
        sizeof(kNew.adc_calibration));
    TestFlashBudget() = budget;
    s.SavePersistentData();
    TestFlashBudget() = -1;
    if (HoldsCalibration(kMirror, kNew)) {
      RestoreImage();
      Settings t;
      CHECK(t.Init(false));
      memcpy(t.mutable_persistent_data()->adc_calibration,
          kNew.adc_calibration, sizeof(kNew.adc_calibration));
      TestFlashBudget() = budget;
      TestFlashTear() = 1;
      t.SavePersistentData();
      TestFlashBudget() = -1;
      TestFlashTear() = 0;
      TestFlashRepairAll();
      return;
    }
  }
  CHECK(false);
}

// Stock firmware's settings sector, a few saves in, no mirror.
void PrepareStock() {
  Wipe();
  PersistentData d = kOld;
  State st;
  memset(&st, 0, sizeof(st));
  StockStorage stock;
  stock.Init(&d, &st);
  d = kOld;
  stock.SavePersistentData();
  for (int i = 0; i < 5; ++i) {
    st.media = 3;
    st.gain = uint8_t(i + 1);
    stock.SaveState();
  }
  TestFlash().wide_sectors = 0;
}

// Stock firmware's sectors, the settings sector full, no mirror.
void PrepareStockFull() {
  Wipe();
  PersistentData d = kOld;
  State st;
  memset(&st, 0, sizeof(st));
  StockStorage stock;
  stock.Init(&d, &st);
  d = kOld;
  stock.SavePersistentData();
  for (int i = 0; i < kStateChunks - 1; ++i) {
    st.media = 3;
    st.gain = uint8_t(i);
    stock.SaveState();
  }
  TestFlash().wide_sectors = 0;
  Settings s;
  CHECK(s.Init(false));
  s.SaveOptions();  // The mirror and the first record.
}

// Stock reads a calibration chunk carrying the snapshot as its own: same
// tag, size and checksum check, same calibration.
void TestStockReadsSnapshot() {
  test_checker.Start("TestStockReadsSnapshot");
  PrepareRollover();
  Settings s;
  CHECK(s.Init(false));
  ActRollover(&s);
  uint8_t chunk[kCalibrationChunk];
  Peek(chunk, kSector, sizeof(chunk));
  bool carried = false;
  for (size_t i = 8 + sizeof(kOld.adc_calibration); i < sizeof(chunk); ++i) {
    carried = carried || chunk[i] != 0;
  }
  CHECK(carried);
  CHECK(HoldsCalibration(kSector, kOld));
  CHECK(StockLoads(kOld, s.state()));
  PersistentData d;
  State st;
  memset(&d, 0, sizeof(d));
  memset(&st, 0, sizeof(st));
  StockStorage stock;
  CHECK(stock.Init(&d, &st));
  // Stock's own calibration save writes zero padding: no trailer left.
  d = kNew;
  stock.SavePersistentData();
  Peek(chunk, kSector, sizeof(chunk));
  for (size_t i = 8 + sizeof(kNew.adc_calibration); i < sizeof(chunk); ++i) {
    CHECK(chunk[i] == 0);
  }
  Settings back;
  CHECK(back.Init(false) && SameCalibration(back, kNew));
  CHECK(SameOptions(back, Of(s)));
}

void TestCutRollover() {
  test_checker.Start("TestCutRollover");
  const Scenario scenario = { "TestCutRollover", &PrepareRollover,
      &ActRollover, false };
  Run(scenario);
}

void TestCutCompaction() {
  test_checker.Start("TestCutCompaction");
  const Scenario scenario = { "TestCutCompaction", &PrepareCompaction,
      &ActOptions, false };
  Run(scenario);
}

void TestCutRecalibration() {
  test_checker.Start("TestCutRecalibration");
  const Scenario scenario = { "TestCutRecalibration", &PrepareInUse,
      &ActRecalibrate, false };
  Run(scenario);
}

void TestCutMirrorOnly() {
  test_checker.Start("TestCutMirrorOnly");
  const Scenario scenario = { "TestCutMirrorOnly", &PrepareMirrorOnly,
      &ActMirrorOnlyRecalibrate, true };
  Run(scenario);
}

// The ASSIGN routing before the cut: a width or diffusion target, or
// REVERB, each with the settings sector as in use or about to roll over.
int assign_from;

void PrepareAssignment(bool rollover) {
  if (rollover) {
    PrepareRollover();
  } else {
    PrepareInUse();
  }
  Settings s;
  CHECK(s.Init(false));
  s.set_stereo_width(150);
  s.set_diffusion(0.5f);
  s.mutable_state()->assignable_cv_destination = 2;
  s.set_width_assigned(assign_from == 1);
  s.set_diffusion_assigned(assign_from == 2);
  s.SaveState();
  CHECK(s.Init(false) && s.cv_target_ == assign_from);
  CHECK(s.state().assignable_cv_destination == (assign_from ? 0 : 2));
  if (rollover) {
    while (s.chunk_storage_.next_state_chunk_index_ <= kStateChunks) {
      s.mutable_state()->gain = uint8_t(s.state().gain + 1);
      s.SaveState();
    }
  }
}

void PrepareAssignmentInUse() {
  PrepareAssignment(false);
}

void PrepareAssignmentRollover() {
  PrepareAssignment(true);
}

void PrepareDiffusionOnly() {
  PrepareInUse();
  Settings s;
  CHECK(s.Init(false));
  s.set_stereo_width(0);
  s.set_diffusion(0.5f);
  s.mutable_state()->assignable_cv_destination = 2;
  s.SaveState();
}

// [M]+knob from a target: custom amounts replace it.
void ActCustomAmounts(Settings* s) {
  s->set_width_assigned(false);
  s->mutable_state()->assignable_cv_destination = 3;
  s->mutable_state()->assignable_cv_amount[1] = 77;
  s->SaveState();
}

// [M] from REVERB: the width, else the diffusion target.
void ActTarget(Settings* s) {
  s->set_width_assigned(true);
  if (!s->width_assigned()) {
    s->set_diffusion_assigned(true);
  }
  s->SaveState();
}

// [M]+knob to FEEDBACK.
void ActFeedback(Settings* s) {
  s->mutable_state()->assignable_cv_destination = 0;
  s->SaveState();
}

// The width target masked by stock's REVERB, then SEED at power-up.
void PrepareMaskedTarget() {
  assign_from = 1;
  PrepareAssignment(false);
  PersistentData d;
  State st;
  memset(&d, 0, sizeof(d));
  memset(&st, 0, sizeof(st));
  StockStorage stock;
  CHECK(stock.Init(&d, &st));
  st.assignable_cv_destination = 2;
  stock.SaveState();
}

// The same, with sector 15's calibration implausible: the mirror's restores.
void PrepareMaskedRestore() {
  PrepareMaskedTarget();
  const PersistentData implausible = Calibration(0.5f);
  Blank(kSector, kCalibrationChunk);
  PokeChunk(kSector, PersistentData::tag, &implausible, sizeof(implausible));
}

void ActRecovery(Settings* s) {
  s->Init(true);
}

int drop_operations;
int reset_operations;

// Refuses every write once the allowed ones have run.
void RefuseRest() {
  ++reset_operations;
  if (drop_operations > 0 && --drop_operations == 0) {
    TestFlashFailures() = 1000;
  }
}

// SEED at power-up with the masked target's drop refused, some writes going
// through, then the rest refused, then a State save: the old or new routing.
void RunRefusedDrop(const Scenario& scenario) {
  scenario.prepare();
  SaveImage();
  RestoreImage();
  Settings before;
  TestFlashBudget() = 0;
  before.Init(false);
  TestFlashBudget() = -1;
  const Saved old_values = Of(before);
  RestoreImage();
  Settings after;
  drop_operations = 0;
  reset_operations = 0;
  TestFlash().after_operation = &RefuseRest;
  after.Init(true);
  TestFlash().after_operation = 0;
  const int count = reset_operations;
  CHECK(after.Init(false));
  CHECK(!after.cv_target_ && !after.state().assignable_cv_destination);
  const Saved new_values = Of(after);
  for (int refused = 1; refused <= 4; ++refused) {
    for (int allowed = 1; allowed <= count; ++allowed) {
      for (int retry = 0; retry < 2; ++retry) {
        RestoreImage();
        Settings t;
        TestFlashFailures() = refused;
        drop_operations = allowed;
        TestFlash().after_operation = &RefuseRest;
        t.Init(true);
        TestFlash().after_operation = 0;
        TestFlashFailures() = 0;
        if (retry) {
          t.SaveState();
        }
        Settings b;
        CHECK(b.Init(false));
        if (!CHECK(SameAssignment(b, old_values) ||
                SameAssignment(b, new_values))) {
          printf("  %s: refused %d allowed %d retry %d: target %d "
              "destination %d\n", scenario.name, refused, allowed, retry,
              b.cv_target_, b.state().assignable_cv_destination);
        }
      }
    }
  }
}

// One write refused and the rest going through, then a State, options or
// calibration retry: the old or new routing, and [A]'s cue exactly when a reboot loses
// the options.
void RunRefusals(const Scenario& scenario) {
  scenario.prepare();
  SaveImage();
  RestoreImage();
  Settings before;
  TestFlashBudget() = 0;
  before.Init(false);
  TestFlashBudget() = -1;
  const Saved old_values = Of(before);
  RestoreImage();
  Settings s;
  if (!scenario.boot) {
    Boot(&s);
  }
  scenario.act(&s);
  Settings after;
  CHECK(after.Init(false));
  const Saved new_values = Of(after);
  for (int refused = 1; refused <= 8; ++refused) {
    for (int retry = 0; retry < 4; ++retry) {
      RestoreImage();
      Settings t;
      if (!scenario.boot) {
        Boot(&t);
      }
      TestFlashFailures() = refused;
      scenario.act(&t);
      if (retry == 1) {
        t.SaveState();
      } else if (retry == 2) {
        t.SaveOptions();
      } else if (retry == 3) {
        t.SavePersistentData();
      }
      TestFlashFailures() = 0;
      Settings b;
      CHECK(b.Init(false));
      if (!CHECK(SameAssignment(b, old_values) ||
              SameAssignment(b, new_values)) ||
          !CHECK(t.options_refused() == CueDue(t, b))) {
        printf("  %s: refused %d retry %d: target %d destination %d, "
            "refused %d\n", scenario.name, refused, retry, b.cv_target_,
            b.state().assignable_cv_destination, t.options_refused());
      }
    }
  }
}

// Custom amounts with the State skipped for low supply.
void ActSkippedCustomAmounts(Settings* s) {
  TestFlash().supply_low = true;
  ActCustomAmounts(s);
  TestFlash().supply_low = false;
}

void ActWidthOff(Settings* s) {
  s->set_stereo_width(0);
  s->SaveState();
}

// Two saves in one session, each write of the second cut: the routing the
// first left, or the second's.
void RunSecondSave(void (*first)(Settings*), void (*second)(Settings*)) {
  PrepareAssignmentInUse();
  SaveImage();
  Saved old_values = Saved();
  Saved new_values = Saved();
  int count = -1;
  for (int cut = -1; cut <= count; ++cut) {
    for (int tear = 0; tear < (cut >= 0 && cut < count ? kTears : 1);
        ++tear) {
      RestoreImage();
      Settings s;
      Boot(&s);
      first(&s);
      if (cut < 0) {
        Settings b;
        TestFlashBudget() = 0;
        b.Init(false);
        TestFlashBudget() = -1;
        old_values = Of(b);
      }
      const uint32_t operations = test_writes + TestFlashErases();
      TestFlashBudget() = cut;
      TestFlashTear() = tear;
      second(&s);
      TestFlashBudget() = -1;
      TestFlashTear() = 0;
      Settings b;
      CHECK(b.Init(false));
      if (cut < 0) {
        count = int(test_writes + TestFlashErases() - operations);
        new_values = Of(b);
      } else if (!CHECK(SameAssignment(b, old_values) ||
          SameAssignment(b, new_values))) {
        printf("  TestCutAssignment: second save cut %d tear %d: target %d "
            "destination %d\n", cut, tear, b.cv_target_,
            b.state().assignable_cv_destination);
      }
    }
  }
}

// Every cut of an [M] assignment leaves the old or new routing whole; the
// rollover's cuts for the target cleared, the refusals in use.
void TestCutAssignment() {
  test_checker.Start("TestCutAssignment");
  for (assign_from = 0; assign_from < 3; ++assign_from) {
    const Scenario scenario = { "TestCutAssignment", &PrepareAssignmentInUse,
        assign_from ? &ActCustomAmounts : &ActTarget, false };
    Run(scenario);
    if (assign_from < 2) {
      RunRefusals(scenario);
    }
  }
  assign_from = 1;
  const Scenario rollover = { "TestCutAssignment", &PrepareAssignmentRollover,
      &ActCustomAmounts, false };
  Run(rollover);
  // From REVERB to diffusion too, with the width off.
  assign_from = 0;
  const Scenario diffusion = { "TestCutAssignment", &PrepareDiffusionOnly,
      &ActTarget, false };
  Run(diffusion);
  // A SEED reset over a target stock masked: REVERB or the defaults.
  const Scenario reset = { "TestCutAssignment", &PrepareMaskedTarget,
      &ActRecovery, true };
  Run(reset);
  RunRefusals(reset);
  RunRefusedDrop(reset);
  const Scenario restore = { "TestCutAssignment", &PrepareMaskedRestore,
      &ActRecovery, true };
  Run(restore);
  RunRefusedDrop(restore);
  // FEEDBACK from REVERB over the masked target: REVERB or FEEDBACK.
  const Scenario feedback = { "TestCutAssignment", &PrepareMaskedTarget,
      &ActFeedback, false };
  Run(feedback);
  RunRefusals(feedback);
  // A target set, then replaced, in one session.
  assign_from = 0;
  RunSecondSave(&ActTarget, &ActCustomAmounts);
  // A held target, then its width turned off.
  assign_from = 1;
  RunSecondSave(&ActSkippedCustomAmounts, &ActWidthOff);
}

// SEED at power-up over a masked target with every write refused: the reset
// waits in RAM, and the next save lands it whole.
void TestRefusedSeedReset() {
  test_checker.Start("TestRefusedSeedReset");
  PrepareMaskedTarget();
  {
    PersistentData d;
    State st;
    memset(&d, 0, sizeof(d));
    memset(&st, 0, sizeof(st));
    StockStorage stock;
    CHECK(stock.Init(&d, &st));
    st.assignable_cv_amount[0] = 7;
    stock.SaveState();
  }
  TestFlash().supply_low = true;
  Settings s;
  s.Init(true);
  TestFlash().supply_low = false;
  CHECK(s.state().assignable_cv_amount[0] == 255);
  CHECK(!s.cv_target_ && !s.state().assignable_cv_destination);
  CHECK(s.unsaved());  // [A] blinks until it is saved.
  Settings b;
  CHECK(b.Init(false) && !b.cv_target_);
  CHECK(b.state().assignable_cv_destination == 2);
  CHECK(!b.unsaved());
  s.SaveState();
  CHECK(!s.unsaved());
  Settings c;
  CHECK(c.Init(false) && !c.cv_target_);
  CHECK(!c.state().assignable_cv_destination);
  CHECK(c.state().assignable_cv_amount[0] == 255);
  // A reset with no target to drop, refused too, in use or restored.
  for (int i = 0; i < 4; ++i) {
    const bool restored = i & 1;
    const bool low = i < 2;
    State st = c.state();
    st.assignable_cv_destination = 2;
    c.state_ = st;
    CHECK(c.SaveState());
    if (restored) {
      TestFlashDamage(0x081e0000);  // The calibration comes from the mirror.
    }
    TestFlash().supply_low = low;
    Settings u;
    u.Init(true);
    TestFlash().supply_low = false;
    CHECK(!u.state().assignable_cv_destination);
    // Restored, boot loads the defaults too: nothing left to cue.
    CHECK(u.unsaved() == (low && !restored));
    CHECK(u.SaveState() && !u.unsaved());
    Settings v;
    CHECK(v.Init(false) && !v.state().assignable_cv_destination);
  }
  // The masked State at the defaults but for REVERB: a refused reset still
  // cues, a reboot routing REVERB.
  Wipe();
  Settings fresh;
  fresh.Init(false);
  State defaults = fresh.state();
  PrepareMaskedTarget();
  {
    PersistentData d;
    State st;
    memset(&d, 0, sizeof(d));
    memset(&st, 0, sizeof(st));
    StockStorage stock;
    CHECK(stock.Init(&d, &st));
    st = defaults;
    st.assignable_cv_destination = 2;
    stock.SaveState();
  }
  TestFlash().supply_low = true;
  Settings held;
  held.Init(true);
  TestFlash().supply_low = false;
  CHECK(!held.state().assignable_cv_destination);
  CHECK(held.unsaved());
  // An options save alone leaves the reset, and its cue, pending.
  held.SaveOptions();
  CHECK(held.unsaved());
  Settings routed;
  CHECK(routed.Init(false) && routed.state().assignable_cv_destination == 2);
  // The first drop refused by a dip, the second saved with the reset.
  PrepareMaskedTarget();
  TestFlash().pvd_reads = 0;
  TestFlash().supply_dips = 1;
  Settings dip;
  dip.Init(true);
  TestFlash().supply_dips = 0;
  CHECK(!dip.unsaved());
  Settings dropped;
  CHECK(dropped.Init(false) && !dropped.cv_target_);
  CHECK(!dropped.state().assignable_cv_destination);
  // With a new profile's start quality, whose save writes the State as
  // staged, then its record refused: REVERB, never the width target.
  uint8_t profile[kProfileSize];
  ProfileWithEntry(profile, FEATURE_START_QUALITY, PROFILE_FIXED, 4);
  PrepareMaskedTarget();
  TestFlash().supply_low = true;
  Settings r;
  r.Init(true, profile);
  TestFlash().supply_low = false;
  CHECK(r.start_quality_pending_);
  r.chunk_storage_.compaction_failed_ = true;
  TestFlash().refused_word = 0x081c0000 + kCalibrationChunk + \
      kRecordChunk * (r.chunk_storage_.next_record_index_ - 1);
  r.SaveOptions();
  TestFlash().refused_word = 0;
  Settings d;
  CHECK(d.Init(false, profile) && !d.cv_target_);
  CHECK(d.state().assignable_cv_destination == 2);
}

// FEEDBACK over a masked target, skipped for low supply, then a calibration
// save: REVERB, until a State save lands FEEDBACK.
void TestSkippedFeedback() {
  test_checker.Start("TestSkippedFeedback");
  PrepareMaskedTarget();
  Settings f;
  CHECK(f.Init(false) && f.state().assignable_cv_destination == 2);
  TestFlash().supply_low = true;
  ActFeedback(&f);
  TestFlash().supply_low = false;
  CHECK(f.SavePersistentData());
  CHECK(f.options_refused());
  Settings b;
  CHECK(b.Init(false) && !b.cv_target_);
  CHECK(b.state().assignable_cv_destination == 2);
  f.SaveState();
  CHECK(!f.options_refused());
  Settings c;
  CHECK(c.Init(false) && !c.cv_target_);
  CHECK(!c.state().assignable_cv_destination);
  // From REVERB alone, FEEDBACK with a new profile's start quality pending
  // lands at once.
  uint8_t profile[kProfileSize];
  ProfileWithEntry(profile, FEATURE_START_QUALITY, PROFILE_FIXED, 4);
  assign_from = 0;
  PrepareAssignment(false);
  Settings r;
  CHECK(r.Init(false, profile) && r.start_quality_pending_);
  ActFeedback(&r);
  Settings e;
  CHECK(e.Init(false, profile) && !e.cv_target_);
  CHECK(!e.state().assignable_cv_destination);
  // FEEDBACK with a new profile's start quality pending: every cut leaves
  // REVERB or FEEDBACK, and the save lands FEEDBACK.
  PrepareMaskedTarget();
  SaveImage();
  int count = -1;
  for (int cut = -1; cut <= count; ++cut) {
    for (int tear = 0; tear < (cut >= 0 && cut < count ? kTears : 1);
        ++tear) {
      RestoreImage();
      Settings q;
      CHECK(q.Init(false, profile) && q.start_quality_pending_);
      const uint32_t operations = test_writes + TestFlashErases();
      TestFlashBudget() = cut;
      TestFlashTear() = tear;
      ActFeedback(&q);
      TestFlashBudget() = -1;
      TestFlashTear() = 0;
      if (cut < 0) {
        count = int(test_writes + TestFlashErases() - operations);
        CHECK(!q.options_refused());
      }
      Settings d;
      CHECK(d.Init(false, profile));
      const uint8_t destination = d.state().assignable_cv_destination;
      if (!CHECK(!d.cv_target_ && (destination == 2 || !destination)) ||
          !CHECK(cut >= 0 || !destination)) {
        printf("  start quality cut %d tear %d: target %d destination %d\n",
            cut, tear, d.cv_target_, destination);
      }
    }
  }
  // A record of another version routes nothing: FEEDBACK over a saved
  // REVERB is packed for the State though the options write fails.
  assign_from = 0;
  PrepareAssignment(false);
  {
    Settings o;
    CHECK(o.Init(false));
    o.record_.version = kOptionsRecordVersion + 1;
    CHECK(o.chunk_storage_.SaveRecord());
  }
  Settings v;
  CHECK(v.Init(false) && v.state().assignable_cv_destination == 2);
  v.mutable_state()->assignable_cv_destination = 0;
  v.PackState();
  CHECK(!v.destination_held_ && !v.stored_state_.assignable_cv_destination);
  // [M] from a saved REVERB to the width target with the start quality
  // pending, near a full sector: an extra erase at most, nothing lost.
  int erased = 0;
  for (int fill = kStateChunks - 2; fill <= kStateChunks + 1; ++fill) {
    assign_from = 0;
    PrepareAssignment(false);
    {
      Settings p;
      CHECK(p.Init(false));
      while (p.chunk_storage_.next_state_chunk_index_ < fill) {
        p.mutable_state()->gain = uint8_t(p.state().gain + 1);
        p.SaveState();
      }
    }
    Settings t;
    CHECK(t.Init(false, profile) && t.start_quality_pending_);
    const uint32_t erases = TestFlashErases();
    ActTarget(&t);
    erased += TestFlashErases() > erases;
    CHECK(!t.unsaved());
    Settings w;
    CHECK(w.Init(false, profile) && !w.start_quality_pending_);
    CHECK(w.cv_target_ == 1 && !w.state().assignable_cv_destination);
    CHECK(w.state().media == t.state().media);
  }
  CHECK(erased > 0);
}

// [M]+knob from a saved width target to custom amounts, the settings sector
// full and the options journal one slot above its reserve, or its next slot
// torn by a cut: the deferred record folds into the State's rewrite, one
// erase per sector.
void TestAssignmentOneErase() {
  test_checker.Start("TestAssignmentOneErase");
  for (int torn = 0; torn < 2; ++torn) {
    assign_from = 1;
    PrepareAssignment(false);
    Settings s;
    CHECK(s.Init(false) && s.cv_target_ == 1);
    while (s.chunk_storage_.next_state_chunk_index_ <= kStateChunks) {
      s.mutable_state()->gain = uint8_t(s.state().gain + 1);
      s.SaveState();
    }
    int scale = 0;
    while (!torn && s.chunk_storage_.FreeSlots() > kReservedSlots + 1) {
      scale = !scale;
      s.set_pitch_scale(scale ? PITCH_SCALE_MINOR : PitchScale(0));
      CHECK(s.SaveOptions());
    }
    if (torn) {
      TestFlashBudget() = 1;
      s.set_pitch_scale(PitchScale(!s.pitch_scale()));
      s.SaveOptions();
      TestFlashBudget() = -1;
      CHECK(s.Init(false) && s.cv_target_ == 1);
      CHECK(s.chunk_storage_.FreeSlots() > kReservedSlots + 1);
      CHECK(!s.chunk_storage_.SlotBlank(
          s.chunk_storage_.next_record_index_));
    } else {
      CHECK(s.chunk_storage_.FreeSlots() == kReservedSlots + 1);
    }
    const uint32_t erases = TestFlashErases();
    ActCustomAmounts(&s);
    if (!CHECK(TestFlashErases() - erases <= 2)) {
      printf("  torn %d: %u\n", torn, unsigned(TestFlashErases() - erases));
    }
    CHECK(!s.unsaved());
    Settings after;
    CHECK(after.Init(false) && !after.cv_target_);
    CHECK(after.state().assignable_cv_destination == 3);
    CHECK(after.state().assignable_cv_amount[1] == 77);
  }
}

// The next boot from this flash, which is left as it was.
bool CueMatchesBoot(const Settings& s, const volatile uint8_t* profile) {
  SaveImage();
  Settings b;
  b.Init(false, profile);
  const bool differs = BootDiffers(s, b);
  RestoreImage();
  return s.unsaved() == differs;
}

// SEED at power-up over a masked target with a new profile's start quality
// pending, the supply dipping for the first PVD reads: [A] blinks exactly
// when the next boot runs with other settings.
void TestSeedResetDips() {
  test_checker.Start("TestSeedResetDips");
  uint8_t profile[kProfileSize];
  ProfileWithEntry(profile, FEATURE_START_QUALITY, PROFILE_FIXED, 4);
  int behind_reverb = 0;
  for (int dips = 0; dips < 32; ++dips) {
    PrepareMaskedTarget();
    TestFlash().pvd_reads = 0;
    TestFlash().supply_dips = dips ? (1u << dips) - 1 : 0;
    Settings s;
    s.Init(true, profile);
    TestFlash().supply_dips = 0;
    if (!CHECK(CueMatchesBoot(s, profile))) {
      printf("  dips %d: cue %d\n", dips, s.unsaved());
    }
    Settings b;
    b.Init(false, profile);
    behind_reverb += b.state().assignable_cv_destination == 2 && \
        !s.state().assignable_cv_destination;
    PrepareMaskedTarget();
  }
  CHECK(behind_reverb > 0);
}

// The factory profile with a feature's entry set, or added.
void ProfileWith(uint8_t* b, uint8_t feature, uint8_t state, uint8_t value) {
  ProfileTemplate(b);
  for (int i = 0; i < b[5]; ++i) {
    uint8_t* entry = b + 16 + 6 * i;
    if (entry[0] == feature) {
      entry[1] = state;
      entry[2] = value;
      if (state != PROFILE_ADJUSTABLE) {
        entry[3] = entry[4] = entry[5] = 0;
      }
      ProfileChecksum(b);
      return;
    }
  }
  ProfileWithEntry(b, feature, state, value);
}

// A profile's values or a restored recording's quality change what boot runs
// with, not what is saved: [A] stays quiet.
void TestCueProfileValues() {
  test_checker.Start("TestCueProfileValues");
  uint8_t before[kProfileSize];
  uint8_t after[kProfileSize];
  // A target saved at its profile's amount; the next profile's is off.
  for (int target = 1; target <= 2; ++target) {
    const uint8_t feature = target == 1 ? FEATURE_WIDTH : FEATURE_DIFFUSION;
    ProfileWith(before, feature, PROFILE_ADJUSTABLE, 100);
    ProfileWith(after, feature, PROFILE_ADJUSTABLE, target == 1 ? 0 : 1);
    PrepareInUse();
    Settings s;
    CHECK(s.Init(false, before) && !s.profile_locked());
    s.mutable_state()->assignable_cv_destination = 0;
    s.set_width_assigned(target == 1);
    s.set_diffusion_assigned(target == 2);
    CHECK(s.SaveState() && s.cv_target_ == target && !s.unsaved());
    Settings t;
    CHECK(t.Init(false, after) && !t.profile_locked());
    CHECK(!t.cv_target_ && !t.unsaved());
    CHECK(CueMatchesBoot(t, after));
  }
  // A saved target past the known ones routes nothing.
  PrepareInUse();
  {
    Settings s;
    CHECK(s.Init(false));
    s.mutable_state()->assignable_cv_destination = 0;
    CHECK(s.SaveState());
    s.record_.cv_target = 3;
    CHECK(s.chunk_storage_.SaveRecord());
    Settings t;
    CHECK(t.Init(false) && t.stored_record_.cv_target == 3);
    CHECK(!t.cv_target_ && !t.unsaved());
    CHECK(CueMatchesBoot(t, kProfileBlock));
  }
  // Automatic gain saved, then a profile with manual gain.
  PrepareInUse();
  {
    Settings s;
    CHECK(s.Init(false));
    s.mutable_state()->gain = 0;
    CHECK(s.SaveState());
  }
  ProfileWith(after, FEATURE_MANUAL_GAIN, PROFILE_FIXED, 1);
  Settings manual;
  CHECK(manual.Init(false, after) && !manual.profile_locked());
  CHECK(manual.state().gain && !manual.unsaved());
  // A restored recording keeps its own quality.
  ProfileWith(before, FEATURE_START_QUALITY, PROFILE_FIXED, 4);
  PrepareInUse();
  Settings frozen;
  CHECK(frozen.Init(false));
  frozen.mutable_state()->media = 1;
  frozen.mutable_state()->frozen = 1;
  CHECK(frozen.SaveState() && !frozen.unsaved());
  CHECK(frozen.Init(false, before) && frozen.state().media == 1);
  CHECK(!frozen.unsaved() && CueMatchesBoot(frozen, before));
  frozen.mutable_state()->media = 2;
  CHECK(frozen.unsaved() && CueMatchesBoot(frozen, before));
}

uint32_t cue_seed = 1;

int CueRandom(int n) {
  cue_seed = cue_seed * 1103515245 + 12345;
  return (cue_seed >> 16) % n;
}

// Random edits and saves, the supply refusing, dipping and recovering
// within and between them: after every step [A] blinks exactly when the
// next boot runs with other settings.
void TestCueMatchesBoot() {
  test_checker.Start("TestCueMatchesBoot");
  uint8_t quality[kProfileSize];
  ProfileWithEntry(quality, FEATURE_START_QUALITY, PROFILE_FIXED, 4);
  uint8_t mono[kProfileSize];
  ProfileWith(mono, FEATURE_MONOPHONIC, PROFILE_FIXED, 1);
  uint8_t rejected[kProfileSize];
  ProfileTemplate(rejected);
  rejected[16] = FEATURE_LAST;
  ProfileChecksum(rejected);
  uint8_t manual[kProfileSize];
  ProfileWith(manual, FEATURE_MANUAL_GAIN, PROFILE_FIXED, 1);
  const volatile uint8_t* const profiles[] = {
    kProfileBlock, quality, mono, rejected, manual
  };
  int cued = 0;
  for (int run = 0; run < 120; ++run) {
    const volatile uint8_t* profile = profiles[run % 5];
    assign_from = CueRandom(3);
    PrepareAssignment(run % 6 == 0);
    if (run % 9 == 1) {
      PrepareMaskedTarget();
    } else if (run % 9 == 4) {
      Settings full;
      CHECK(full.Init(false));
      FillJournal(&full);
    } else if (run % 7 == 3) {
      Wipe();  // A new module.
    } else if (run % 7 == 5) {
      Settings other;  // Another version's record.
      CHECK(other.Init(false));
      other.mutable_state()->media = 1;
      CHECK(other.SaveState());
      other.record_.version = kOptionsRecordVersion + 1;
      CHECK(other.chunk_storage_.SaveRecord());
    }
    Settings s;
    // Some boots refuse their writes.
    TestFlash().supply_low = run % 7 == 3 || run % 11 == 5;
    s.Init(run % 8 == 2, profile);
    TestFlash().supply_low = false;
    CHECK(s.profile_locked() == (run % 5 == 3));
    if (!CHECK(CueMatchesBoot(s, profile))) {
      printf("  run %d boot: cue %d\n", run, s.unsaved());
    }
    for (int step = 0; step < 40; ++step) {
      const int supply = CueRandom(4);
      // Writes may also fail outright, from any one on.
      TestFlashBudget() = CueRandom(4) ? -1 : CueRandom(60);
      TestFlash().supply_low = supply == 1;
      TestFlash().pvd_reads = 0;
      TestFlash().supply_dips = supply == 2 ? (1u << CueRandom(24)) - 1
          : supply == 3 ? 1u << CueRandom(24) : 0;
      State* state = s.mutable_state();
      switch (CueRandom(14)) {
        case 0: state->gain = CueRandom(3) ? CueRandom(256) : 0; break;
        case 1: state->media = CueRandom(4); break;
        case 2: state->assignable_cv_destination = CueRandom(4); break;
        case 3: state->assignable_cv_amount[CueRandom(3)] = CueRandom(256);
          break;
        case 4: s.set_width_assigned(CueRandom(2)); break;
        case 5: s.set_diffusion_assigned(CueRandom(2)); break;
        case 6: s.set_stereo_width(StereoWidth(CueRandom(256))); break;
        case 7: s.set_diffusion(CueRandom(4) / 3.0f); break;
        case 8: s.set_pitch_scale(PitchScale(CueRandom(3))); break;
        case 9: s.SaveOptions(); break;
        case 10: state->frozen = CueRandom(2); break;
        case 11: state->disable_autosave = CueRandom(2); break;
        default: s.SaveState(); break;
      }
      TestFlash().supply_low = false;
      TestFlash().supply_dips = 0;
      TestFlashBudget() = -1;
      if (!CHECK(CueMatchesBoot(s, profile))) {
        printf("  run %d step %d: cue %d\n", run, step, s.unsaved());
      }
      cued += s.unsaved();
    }
  }
  CHECK(cued > 0);
}

// Saved options that no longer read back, an edit refused, then undone: RAM
// holds the old options again, which boot has lost.
void TestCueLostRecord() {
  test_checker.Start("TestCueLostRecord");
  PrepareInUse();
  Settings s;
  CHECK(s.Init(false));
  s.set_pitch_scale(PitchScale(1));
  CHECK(s.SaveState() && !s.unsaved());
  Wipe();
  TestFlash().supply_low = true;
  s.set_pitch_scale(PitchScale(0));
  CHECK(!s.SaveOptions());
  s.set_pitch_scale(PitchScale(1));
  TestFlash().supply_low = false;
  CHECK(s.unsaved() && CueMatchesBoot(s, kProfileBlock));
}

// SEED at power-up with the options journal full, over a target stock
// masked or not: each sector is erased once, and the reset loads whole.
void TestSeedResetErases() {
  test_checker.Start("TestSeedResetErases");
  for (int masked = 0; masked < 2; ++masked) {
    if (masked) {
      PrepareMaskedTarget();
    } else {
      assign_from = 1;
      PrepareAssignment(false);
    }
    Settings s;
    CHECK(s.Init(false));
    FillJournal(&s);
    const uint32_t erases = TestFlashErases();
    Settings r;
    r.Init(true);
    const uint32_t count = TestFlashErases() - erases;
    CHECK(!r.unsaved());
    if (!CHECK(count <= 2)) {
      printf("  masked %d: %u erases\n", masked, unsigned(count));
    }
    Settings b;
    CHECK(b.Init(false) && !b.cv_target_);
    CHECK(!b.state().assignable_cv_destination);
  }
}

// The first save after a new profile's start quality sets a target: every
// cut leaves REVERB or the width target.
void TestCutStartQualityAssignment() {
  test_checker.Start("TestCutStartQualityAssignment");
  uint8_t profile[kProfileSize];
  ProfileWithEntry(profile, FEATURE_START_QUALITY, PROFILE_FIXED, 4);
  PrepareInUse();
  {
    Settings s;
    CHECK(s.Init(false));
    s.set_stereo_width(150);
    s.mutable_state()->media = 2;
    s.mutable_state()->assignable_cv_destination = 2;
    s.SaveState();
  }
  SaveImage();
  int count = -1;
  for (int cut = -1; cut <= count; ++cut) {
    for (int tear = 0; tear < (cut >= 0 && cut < count ? kTears : 1);
        ++tear) {
      RestoreImage();
      Settings s;
      CHECK(s.Init(false, profile) && s.start_quality_pending_);
      const uint32_t operations = test_writes + TestFlashErases();
      TestFlashBudget() = cut;
      TestFlashTear() = tear;
      s.set_width_assigned(true);
      s.SaveState();
      TestFlashBudget() = -1;
      TestFlashTear() = 0;
      if (cut < 0) {
        count = int(test_writes + TestFlashErases() - operations);
      }
      Settings b;
      CHECK(b.Init(false, profile));
      const bool reverb = !b.cv_target_ && \
          b.state().assignable_cv_destination == 2;
      const bool width = b.width_assigned() && \
          !b.state().assignable_cv_destination;
      if (!CHECK(reverb || width) || !CHECK(cut >= 0 || width)) {
        printf("  cut %d tear %d: target %d destination %d\n", cut, tear,
            b.cv_target_, b.state().assignable_cv_destination);
      }
      CHECK(s.options_refused() == CueDue(s, b));
    }
  }
  CHECK(count > 0);
  // From the width target, custom amounts refused for low supply, then a
  // recalibration: [A] meanwhile, and each cut leaves width or the amounts.
  PrepareInUse();
  {
    Settings s;
    CHECK(s.Init(false));
    s.set_stereo_width(150);
    s.set_width_assigned(true);
    s.mutable_state()->media = 2;
    s.SaveState();
  }
  SaveImage();
  const PersistentData recalibrated = Calibration(0.07f);
  count = -1;
  for (int cut = -1; cut <= count; ++cut) {
    for (int tear = 0; tear < (cut >= 0 && cut < count ? kTears : 1);
        ++tear) {
      RestoreImage();
      Settings s;
      CHECK(s.Init(false, profile) && s.start_quality_pending_);
      ActSkippedCustomAmounts(&s);
      CHECK(s.options_refused());
      *s.mutable_persistent_data() = recalibrated;
      const uint32_t operations = test_writes + TestFlashErases();
      TestFlashBudget() = cut;
      TestFlashTear() = tear;
      s.SavePersistentData();
      TestFlashBudget() = -1;
      TestFlashTear() = 0;
      if (cut < 0) {
        count = int(test_writes + TestFlashErases() - operations);
      }
      Settings b;
      CHECK(b.Init(false, profile));
      const bool width = b.width_assigned() && \
          !b.state().assignable_cv_destination;
      const bool amounts = !b.cv_target_ && \
          b.state().assignable_cv_destination == 3;
      if (!CHECK(width || amounts)) {
        printf("  recalibration cut %d tear %d: target %d destination %d\n",
            cut, tear, b.cv_target_, b.state().assignable_cv_destination);
      }
    }
  }
}

// An RC1 journal with no free slot: the record staged before the erase.
void TestCutEarlierFullJournal() {
  test_checker.Start("TestCutEarlierFullJournal");
  const Scenario scenario = { "TestCutEarlierFullJournal",
      &PrepareFullEarlierJournal, &ActOptions, false };
  Run(scenario);
  // A staging slot that refuses its first word is passed over.
  PrepareFullEarlierJournal();
  TestFlash().refused_word = 0x081c0000 - kStagingSize;
  Settings s;
  CHECK(s.Init(false));
  s.set_pitch_scale(PITCH_SCALE_SHRI);
  CHECK(s.SaveOptions());
  CHECK(!s.options_refused());
  TestFlash().refused_word = 0;
  Settings loaded;
  CHECK(loaded.Init(false) && loaded.pitch_scale() == PITCH_SCALE_SHRI);
}

void TestCutStaleMirror() {
  test_checker.Start("TestCutStaleMirror");
  const Scenario scenario = { "TestCutStaleMirror", &PrepareStaleMirror,
      &ActOptions, false };
  Run(scenario);
}

void TestCutStagedRestore() {
  test_checker.Start("TestCutStagedRestore");
  const Scenario scenario = { "TestCutStagedRestore", &PrepareCutStaging,
      &ActBoot, true };
  Run(scenario);
}

void TestCutFactoryRestore() {
  test_checker.Start("TestCutFactoryRestore");
  const Scenario scenario = { "TestCutFactoryRestore",
      &PrepareFactoryRecalibrationTorn, &ActBoot, true };
  Run(scenario);
}

void TestCutStockRecalibration() {
  test_checker.Start("TestCutStockRecalibration");
  const Scenario scenario = { "TestCutStockRecalibration", &PrepareStock,
      &ActRecalibrate, false };
  Run(scenario);
}

void TestCutStockRollover() {
  test_checker.Start("TestCutStockRollover");
  const Scenario scenario = { "TestCutStockRollover", &PrepareStockFull,
      &ActRollover, false };
  Run(scenario);
}

void TestCutBootRestore() {
  test_checker.Start("TestCutBootRestore");
  const Scenario scenario = { "TestCutBootRestore", &PrepareCutRollover,
      &ActBoot, true };
  Run(scenario);
  // The State the rollover was saving, from its copy.
  RestoreImage();
  Settings s;
  CHECK(s.Init(false));
  CHECK(!memcmp(&s.state(), &cut_rollover_state, sizeof(State)));
}

// Stock saves the very calibration a completed rewrite replaced, after a
// newer State: the rewrite's State copy is not taken for a pending one.
void TestStockSameCalibration() {
  test_checker.Start("TestStockSameCalibration");
  PrepareStock();
  {
    Settings s;
    CHECK(s.Init(false));
    while (s.chunk_storage_.next_state_chunk_index_ <= kStateChunks) {
      s.mutable_state()->gain = uint8_t(s.state().gain + 1);
      s.SaveState();
    }
    s.mutable_state()->gain = 200;
    CHECK(s.SaveState());  // The rollover, its copy in the mirror.
  }
  PersistentData d;
  State st;
  memset(&d, 0, sizeof(d));
  memset(&st, 0, sizeof(st));
  StockStorage stock;
  CHECK(stock.Init(&d, &st));
  st.gain = 9;
  stock.SaveState();
  d = kOld;  // Zero padding, as stock saves it.
  stock.SavePersistentData();
  Settings back;
  CHECK(back.Init(false) && back.state().gain == 9);
}

// Neither calibration usable: the boot plays the defaults, which a reboot
// plays again, so [A] stays quiet.
void TestDamagedBootQuiet() {
  test_checker.Start("TestDamagedBootQuiet");
  PrepareInUse();
  const PersistentData implausible = Calibration(0.5f);
  Blank(kSector, kCalibrationChunk);
  PokeChunk(kSector, PersistentData::tag, &implausible, sizeof(implausible));
  Blank(kMirror, kCalibrationChunk);
  PokeChunk(kMirror, PersistentData::tag, &implausible, sizeof(implausible));
  Settings s;
  s.Init(false);
  CHECK(s.chunk_storage_.record_found());
  CHECK(s.write_locked());
  CHECK(!s.options_refused() && !s.unsaved());
  CHECK(!s.record_durable_);
}

// What a boot loads now, its own writes refused.
OptionsRecord BootRecord() {
  Settings fresh;
  TestFlashBudget() = 0;
  fresh.Init(false);
  TestFlashBudget() = -1;
  return fresh.record_;
}

// Loads answers as a boot would, from flash rather than the journal's view
// in RAM, and leaves that view as it found it.
void TestLoadsReadsAfresh() {
  test_checker.Start("TestLoadsReadsAfresh");
  // Since this module booted, a save staged the record and was cut while
  // erasing the journal: only the staged copy holds it.
  PrepareStaleMirror();
  Settings early;
  CHECK(early.Init(false));
  const OptionsRecord before = early.record_;
  SaveImage();
  OptionsRecord unsaved = before;
  bool staged = false;
  for (int budget = 1; budget < 16 && !staged; ++budget) {
    for (int tear = 1; tear < kTears && !staged; ++tear) {
      RestoreImage();
      Settings s;
      CHECK(s.Init(false));
      TestFlashBudget() = budget;
      TestFlashTear() = tear;
      ActOptions(&s);
      TestFlashBudget() = -1;
      TestFlashTear() = 0;
      PersistentData mirror;
      staged = s.chunk_storage_.staged_slot_ != 0 && \
          !s.chunk_storage_.ReadMirror(&mirror);
      unsaved = s.record_;
    }
  }
  CHECK(staged);
  const OptionsRecord booted = BootRecord();
  CHECK(!memcmp(&booted, &before, sizeof(OptionsRecord)));
  CHECK(memcmp(&unsaved, &before, sizeof(OptionsRecord)));
  uint8_t view[sizeof(early.chunk_storage_)];
  memcpy(view, &early.chunk_storage_, sizeof(view));
  CHECK(early.chunk_storage_.Loads(before));
  CHECK(!early.chunk_storage_.Loads(unsaved));
  CHECK(!memcmp(view, &early.chunk_storage_, sizeof(view)));
  // No usable calibration: the boot plays the defaults, the staged record
  // unread.
  TestFlashDamage(kSector);
  TestFlashDamage(kMirror);
  CHECK(!early.chunk_storage_.Loads(before));
  TestFlashRepairAll();
}

int main() {
  if (!CHECK(MapBank2())) {
    return 1;
  }
  (void)snapshot;
  TestStockReadsSnapshot();
  TestCutRollover();
  TestCutCompaction();
  TestCutRecalibration();
  TestCutMirrorOnly();
  TestCutEarlierFullJournal();
  TestCutStaleMirror();
  TestCutStagedRestore();
  TestCutFactoryRestore();
  TestCutStockRecalibration();
  TestCutStockRollover();
  TestCutBootRestore();
  TestCutAssignment();
  TestCutStartQualityAssignment();
  TestRefusedSeedReset();
  TestSeedResetErases();
  TestSkippedFeedback();
  TestAssignmentOneErase();
  TestSeedResetDips();
  TestCueProfileValues();
  TestCueMatchesBoot();
  TestCueLostRecord();
  TestStockSameCalibration();
  TestLoadsReadsAfresh();
  TestDamagedBootQuiet();
  test_checker.Start("main");
  CHECK(TestFlash().violations == 0);
  return test_checker.failures() ? 1 : 0;
}
