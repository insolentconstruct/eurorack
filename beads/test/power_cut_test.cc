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
// Erases of each route change, by what is full. The record-first order erased
// as often, except that a page save wrote no State.
const int kRouteErases[2][5] = {
  { 0, 0, 0, 0, 0 },
  { 2, 2, 2, 0, 2 },
};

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
  if (!CHECK(cut_module.options_refused() ==
      !SameOptions(b, Of(cut_module)))) {
    printf("  %s: cut %d tear %d: refused %d, options kept %d\n", name, cut,
        tear, cut_module.options_refused(),
        SameOptions(b, Of(cut_module)));
  }
  const bool ok = booted && !b.write_locked() && \
      (SameCalibration(b, old_cal) || SameCalibration(b, new_cal)) && \
      (SameState(b, old_values) || SameState(b, new_values)) && \
      (SameOptions(b, old_values) || SameOptions(b, new_values));
  if (!CHECK(ok)) {
    printf("  %s: cut %d tear %d: booted %d locked %d cal %d/%d "
        "state %d/%d options %d/%d media %d gain %d\n",
        name, cut, tear, booted, b.write_locked(),
        SameCalibration(b, old_cal), SameCalibration(b, new_cal),
        SameState(b, old_values), SameState(b, new_values),
        SameOptions(b, old_values), SameOptions(b, new_values),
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
  CHECK(!s.options_refused());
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

// #608: the CV route is split between the options record (target) and the
// State (destination, amounts). A boot must find the old route or the new one.
struct Route {
  uint8_t target;
  uint8_t destination;
};

const uint8_t kAmounts[3] = { 10, 200, 30 };
bool route_full;  // The settings sector and the journal, both.

bool HasRoute(const Settings& s, const Route& route) {
  return s.cv_target_ == route.target && \
      s.state().assignable_cv_destination == route.destination && \
      (route.destination != 3 || \
          !memcmp(s.state().assignable_cv_amount, kAmounts, sizeof(kAmounts)));
}

void FillForRoute(Settings* s) {
  if (!route_full) {
    return;
  }
  for (int i = 0;
      s->chunk_storage_.next_state_chunk_index_ <= kStateChunks; ++i) {
    s->mutable_state()->gain = uint8_t(1 + i % 200);
    s->SaveState();
  }
  FillJournal(s);
}

void PrepareRouteWidth() {
  PrepareInUse();
  Settings s;
  CHECK(s.Init(false));
  s.set_stereo_width(150);
  s.set_width_assigned(true);
  s.SaveState();
  FillForRoute(&s);
}

void PrepareRouteCustom() {
  PrepareInUse();
  Settings s;
  CHECK(s.Init(false));
  s.set_stereo_width(150);
  s.mutable_state()->assignable_cv_destination = 3;
  memcpy(s.mutable_state()->assignable_cv_amount, kAmounts, sizeof(kAmounts));
  s.SaveState();
  FillForRoute(&s);
}

// A cut left the new State under the old target.
void PrepareRouteLeftover() {
  PrepareRouteWidth();
  Settings s;
  CHECK(s.Init(false));
  s.stored_state_.assignable_cv_destination = 3;
  CHECK(s.chunk_storage_.SaveState());
}

void FillStates(Settings* s) {
  for (int i = 0;
      s->chunk_storage_.next_state_chunk_index_ <= kStateChunks; ++i) {
    s->mutable_state()->gain = uint8_t(1 + i % 200);
    s->SaveState();
  }
}

// The options sector lost, the record only in the settings sector's
// calibration, that sector full: its rewrite writes the options sector first.
void PrepareRouteMirrorLost() {
  PrepareRouteWidth();
  Settings s;
  CHECK(s.Init(false));
  FillStates(&s);
  s.mutable_state()->gain = 201;
  s.SaveState();  // Rewrites, carrying the record.
  FillStates(&s);
  Blank(kMirror, kSectorSize);
}

// Only the settings sector full: a State write would erase it.
void PrepareRouteStateFull() {
  PrepareRouteWidth();
  Settings s;
  CHECK(s.Init(false));
  FillStates(&s);
}

// WIDTH turned off on a page: the State already holds FEEDBACK.
void ActWidthOffByPage(Settings* s) {
  s->set_stereo_width(0);
  s->SaveOptions();
}

// A step to REVERB refused for a low supply, then one to WIDTH: REVERB was
// never saved, so no boot may find it.
void PrepareRouteDryWet() {
  PrepareInUse();
  Settings s;
  CHECK(s.Init(false));
  s.set_stereo_width(150);
  s.mutable_state()->assignable_cv_destination = 1;
  s.SaveState();
}

void ActRefusedStepThenWidth(Settings* s) {
  const bool low = TestFlash().supply_low;
  TestFlash().supply_low = true;
  s->mutable_state()->assignable_cv_destination = 2;
  s->SaveState();
  TestFlash().supply_low = low;
  s->set_width_assigned(true);
  s->SaveState();
}

void EditToCustom(Settings* s) {
  s->set_width_assigned(false);
  s->mutable_state()->assignable_cv_destination = 3;
  memcpy(s->mutable_state()->assignable_cv_amount, kAmounts, sizeof(kAmounts));
}

void ActToCustom(Settings* s) {
  EditToCustom(s);
  s->SaveState();
}

// An options page's save, or its retry, with the assignment unsaved.
void ActToCustomByPage(Settings* s) {
  EditToCustom(s);
  s->SaveOptions();
}

// [M]'s save refused for a low supply, then the page's retry.
void ActToCustomRetried(Settings* s) {
  const bool low = TestFlash().supply_low;
  TestFlash().supply_low = true;
  ActToCustom(s);
  TestFlash().supply_low = low;
  s->SaveOptions();
}

void ActToFeedback(Settings* s) {
  s->set_width_assigned(false);
  s->SaveState();
}

void ActToWidth(Settings* s) {
  s->set_width_assigned(true);
  s->SaveState();
}

void ActRecalibrateToCustom(Settings* s) {
  EditToCustom(s);
  ActRecalibrate(s);
}

void CheckRoute(const char* name, const char* fault, int at,
    const Route& old_route, const Route& new_route) {
  Settings b;
  const bool booted = b.Init(false);
  if (!CHECK(booted && !b.write_locked() && \
      (HasRoute(b, old_route) || HasRoute(b, new_route)))) {
    printf("  %s full %d: %s %d: target %d destination %d\n", name,
        route_full, fault, at, b.cv_target_,
        b.state().assignable_cv_destination);
  }
  Settings again;
  CHECK(again.Init(false) && SameValues(again, b));
}

// Cut at every erase and program, lose the supply after each, and dip it at
// each reading. Returns the erases of the fault-free save.
int RunRoute(const char* name, void (*prepare)(), void (*act)(Settings*),
    const Route& old_route, const Route& new_route) {
  prepare();
  SaveImage();
  Settings s;
  CHECK(s.Init(false) && HasRoute(s, old_route));
  RestoreImage();
  CHECK(s.Init(false));
  TestFlash().pvd_reads = 0;
  const uint32_t writes = test_writes;
  const uint32_t erases = TestFlashErases();
  act(&s);
  const int reads = TestFlash().pvd_reads;
  const int erased = int(TestFlashErases() - erases);
  const int count = int(test_writes - writes) + erased;
  Settings after;
  CHECK(after.Init(false) && HasRoute(after, new_route));
  printf("  %s full %d: %d operations, %d erases\n", name, route_full, count,
      erased);
  for (int cut = 0; cut < count; ++cut) {
    for (int tear = 0; tear < 2; ++tear) {
      RestoreImage();
      Settings t;
      CHECK(t.Init(false));
      TestFlashBudget() = cut;
      TestFlashTear() = tear;
      act(&t);
      TestFlashBudget() = -1;
      TestFlashTear() = 0;
      CheckRoute(name, "cut", cut, old_route, new_route);
    }
  }
  for (int left = 1; left <= count; ++left) {
    RestoreImage();
    Settings t;
    CHECK(t.Init(false));
    TestFlash().supply_budget = left;
    act(&t);
    TestFlash().supply_budget = 0;
    TestFlash().supply_low = false;
    CheckRoute(name, "supply lost after", left, old_route, new_route);
  }
  for (int read = 0; read < reads && read < 32; ++read) {
    RestoreImage();
    Settings t;
    CHECK(t.Init(false));
    TestFlash().pvd_reads = 0;
    TestFlash().supply_dips = 1u << read;
    act(&t);
    TestFlash().supply_dips = 0;
    CheckRoute(name, "supply dip at read", read, old_route, new_route);
  }
  return erased;
}

void TestCutCvRoute() {
  test_checker.Start("TestCutCvRoute");
  const Route width = { 1, 0 };
  const Route custom = { 0, 3 };
  const Route feedback = { 0, 0 };
  for (int full = 0; full < 2; ++full) {
    route_full = full;
    const int erases[] = {
      RunRoute("width to custom", &PrepareRouteWidth, &ActToCustom,
          width, custom),
      RunRoute("by page", &PrepareRouteWidth, &ActToCustomByPage,
          width, custom),
      RunRoute("refused, retried", &PrepareRouteWidth, &ActToCustomRetried,
          width, custom),
      RunRoute("width to feedback", &PrepareRouteLeftover, &ActToFeedback,
          width, feedback),
      RunRoute("custom to width", &PrepareRouteCustom, &ActToWidth,
          custom, width),
      RunRoute("recalibration", &PrepareRouteWidth, &ActRecalibrateToCustom,
          width, custom),
    };
    if (!full) {
      const Route dry_wet = { 0, 1 };
      RunRoute("refused step, then width", &PrepareRouteDryWet,
          &ActRefusedStepThenWidth, dry_wet, width);
      CHECK(!RunRoute("page, state unchanged", &PrepareRouteStateFull,
          &ActWidthOffByPage, width, feedback));
    }
    if (full) {
      RunRoute("options sector lost", &PrepareRouteMirrorLost, &ActToCustom,
          width, custom);
    }
    // A full store erases for the sector it fills, not once per record.
    for (int i = 0; i < 5; ++i) {
      CHECK(erases[i] == kRouteErases[full][i]);
    }
  }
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
  TestStockSameCalibration();
  TestLoadsReadsAfresh();
  TestDamagedBootQuiet();
  TestCutCvRoute();
  test_checker.Start("main");
  CHECK(TestFlash().violations == 0);
  return test_checker.failures() ? 1 : 0;
}
