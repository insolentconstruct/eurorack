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
// The options record in the calibration mirror sector: its journal, versions
// and checksum, the compactor and its power cuts, the rules that keep a
// calibration in flash, earlier firmware on the same sectors, and foreign
// records in either sector.

#include <sys/wait.h>

#include "beads/test/storage_fixtures.h"

const PersistentData kCalibration = Calibration(0.07f);

// A module in use, then its next save forced to compact: the journal filled
// up to the slots kept for settings copies.
Saved CompactionPending(Settings* s) {
  const Saved saved = Setup(kCalibration, 5);
  CHECK(s->Init(false));
  FillJournal(s);
  return saved;
}

void CheckOptionsGapStillBlank() {
  CHECK(Flash::IsBlank(RecordChunk(3), kRecordChunk));
}

// A later occupied slot requires compaction before programming a blank gap.
void TestOptionsAppendAfterBlankGap() {
  test_checker.Start("TestOptionsAppendAfterBlankGap");
  Setup(kCalibration, 5);
  OptionsRecord record;
  CHECK(RecordAt(2, &record));
  record.values[0] = PITCH_SCALE_MAJOR;
  for (int foreign = 0; foreign < 2; ++foreign) {
    Setup(kCalibration, 5);
    if (foreign) ++record.version;
    PokeChunk(RecordChunk(4), OptionsRecord::tag, &record, sizeof(record));
    Settings s;
    CHECK(s.Init(false) && !s.write_locked());
    s.set_pitch_scale(PITCH_SCALE_MINOR);
    TestFlash().after_operation = &CheckOptionsGapStillBlank;
    s.SaveOptions();
    TestFlash().after_operation = NULL;

    Settings loaded;
    CHECK(loaded.Init(false) && !loaded.write_locked());
    CHECK(loaded.pitch_scale() == PITCH_SCALE_MINOR);
    CHECK(SameCalibration(loaded, kCalibration));
  }
}

void TestRecordJournal() {
  test_checker.Start("TestRecordJournal");
  const Saved saved = Setup(kCalibration, 5);
  OptionsRecord record;
  CHECK(RecordAt(1, &record) && RecordAt(2, &record));
  CHECK(!RecordAt(3, &record));
  Settings s;
  CHECK(s.Init(false));
  CHECK(SameOptions(s, saved));
  CHECK(s.chunk_storage_.next_record_index_ == 3);
  static uint8_t sector[kSectorSize];
  static uint8_t now[kSectorSize];
  Peek(sector, kSector, kSectorSize);
  const uint32_t erases = TestFlashErases();
  for (int i = 0; i < 6; ++i) {
    const uint32_t writes = test_writes;
    s.set_pitch_scale(PitchScale(1 + i));
    s.SaveOptions();
    CHECK(test_writes == writes + 2);
    CHECK(RecordAt(3 + i, &record) && record.values[0] == 1 + i);
  }
  // Nothing changed: nothing written.
  const uint32_t writes = test_writes;
  s.SaveOptions();
  CHECK(test_writes == writes);
  Peek(now, kSector, kSectorSize);
  CHECK(!memcmp(now, sector, kSectorSize));
  CHECK(TestFlashErases() == erases);
  // A state save with nothing else changed is one word, stock's bytes.
  s.mutable_state()->media = 1;
  s.SaveState();
  CHECK(test_writes == writes + 1);
  State wire;
  Peek(&wire, StateChunk(7) + 8, sizeof(wire));
  CHECK(!memcmp(&wire, &s.state(), sizeof(State)));
  for (size_t i = 0; i < sizeof(wire.padding); ++i) {
    CHECK(wire.padding[i] == 0);
  }
  // Both changed, cut after one, two and three words: the record comes
  // first, so a cut never leaves the new state with the old options. Page 5
  // and Rings' polyphony sit in its second word: after one word it is torn,
  // the old one loads.
  for (int cut = 1; cut <= 3; ++cut) {
    const Saved before = Setup(kCalibration, 5);
    Settings both;
    CHECK(both.Init(false));
    both.set_pitch_scale(PITCH_SCALE_MINOR);
    both.mutable_state()->media = 0;
    TestFlashBudget() = cut;
    both.SaveState();
    TestFlashBudget() = -1;
    Settings loaded;
    CHECK(loaded.Init(false));
    CHECK(loaded.pitch_scale() == (cut >= 2
        ? PITCH_SCALE_MINOR : PitchScale(before.values[FEATURE_PITCH])));
    CHECK(loaded.state().media == (cut == 3 ? 0 : before.state.media));
    CHECK(before.values[FEATURE_PITCH] != PITCH_SCALE_MINOR);
  }
}

// The firmware's checksum is the unsigned byte sum, as Python tools compute.
void TestRecordChecksum() {
  test_checker.Start("TestRecordChecksum");
  Setup(kCalibration, 0);
  Settings s;
  CHECK(s.Init(false));
  uint8_t* bytes = reinterpret_cast<uint8_t*>(&s.record_);
  for (size_t i = 0; i < sizeof(OptionsRecord); ++i) {
    bytes[i] = uint8_t(i * 37 + 200);
  }
  const int index = s.chunk_storage_.next_record_index_;
  CHECK(s.chunk_storage_.SaveRecord());
  uint8_t header[8];
  Peek(header, RecordChunk(index), sizeof(header));
  CHECK(header[0] == 'D' && header[1] == 'R' && header[2] == 'Z');
  CHECK(header[3] == 'L' && header[4] == 56 && header[5] == 0);
  CHECK(header[6] == 0xab && header[7] == 0xe2);
}

// The latest structurally valid slot decides; another version, or a bad
// tag, size or checksum in the only slot, gives the profile's defaults.
void TestRecordVersions() {
  test_checker.Start("TestRecordVersions");
  const Saved defaults = Defaults();
  Settings writer;
  Setup(kCalibration, 0);
  CHECK(writer.Init(false));
  writer.set_output_limiter_mode(OUTPUT_LIMITER_FAST);
  writer.PackRecord();
  const OptionsRecord ours = writer.record_;
  OptionsRecord other = ours;
  other.version = kOptionsRecordVersion + 1;
  other.values[kRecordOffsets[FEATURE_LIMITER] - 8] = OUTPUT_LIMITER_OFF;
  const uint8_t torn[32] = { 0x44, 0x52, 0x5a, 0x4c, 56, 0, 0, 0 };
  for (int fixture = 0; fixture < 3; ++fixture) {
    Setup(kCalibration, 0);
    Blank(RecordChunk(1), kSectorSize - kCalibrationChunk);
    if (fixture == 0) {
      // Ours, then a newer firmware's.
      PokeChunk(RecordChunk(1), OptionsRecord::tag, &ours, 56);
      PokeChunk(RecordChunk(2), OptionsRecord::tag, &other, 56);
    } else if (fixture == 1) {
      // A newer firmware's, then a torn slot.
      PokeChunk(RecordChunk(1), OptionsRecord::tag, &other, 56);
      Poke(RecordChunk(2), torn, sizeof(torn));
    } else {
      // A newer firmware's, then ours after a downgrade.
      PokeChunk(RecordChunk(1), OptionsRecord::tag, &other, 56);
      PokeChunk(RecordChunk(2), OptionsRecord::tag, &ours, 56);
    }
    Settings s;
    CHECK(s.Init(false));
    CHECK(s.output_limiter_mode() ==
        (fixture == 2 ? OUTPUT_LIMITER_FAST : OUTPUT_LIMITER_STOCK));
    if (fixture < 2) {
      CHECK(SameOptions(s, defaults));
    }
    // Our next save appends our version after it.
    s.set_output_limiter_mode(OUTPUT_LIMITER_FAST);
    s.SaveOptions();
    Settings loaded;
    CHECK(loaded.Init(false));
    CHECK(loaded.output_limiter_mode() == OUTPUT_LIMITER_FAST);
  }
  // One slot with each fault.
  for (int fault = 0; fault < 5; ++fault) {
    Setup(kCalibration, 0);
    Blank(RecordChunk(1), kSectorSize - kCalibrationChunk);
    OptionsRecord r = ours;
    uint32_t tag = OptionsRecord::tag;
    uint16_t size = 56;
    if (fault == 0) {
      tag = 0x4c5a5245;
    } else if (fault == 1) {
      size = 55;
    } else if (fault == 3) {
      r.version = 0;
    } else if (fault == 4) {
      r.version = 0xff;
    }
    PokeChunk(RecordChunk(1), tag, &r, size);
    if (fault == 2) {
      uint8_t byte = 0x12;
      Poke(RecordChunk(1) + 20, &byte, 1);  // Checksum fails.
    }
    Settings s;
    CHECK(s.Init(false));
    CHECK(SameOptions(s, defaults));
  }
}

// A torn slot, failing its checksum, ends the journal: the slot before it
// loads, and the next save compacts.
void TestTornRecord() {
  test_checker.Start("TestTornRecord");
  const Saved saved = Setup(kCalibration, 5);
  uint8_t word[32];
  Peek(word, RecordChunk(2), sizeof(word));
  word[9] ^= 0x40;
  Poke(RecordChunk(3), word, sizeof(word));
  Settings s;
  CHECK(s.Init(false));
  CHECK(SameOptions(s, saved));
  CHECK(s.chunk_storage_.next_record_index_ == 3);
  const uint32_t erases = TestFlashErases();
  s.set_pitch_scale(PITCH_SCALE_MAJOR);
  Keep(kCalibration, kCalibration);
  s.SaveOptions();
  CHECK(Release());
  // The settings sector's rewrite carrying the record, then the mirror's.
  CHECK(TestFlashErases() == erases + 2);
  CHECK(s.chunk_storage_.next_record_index_ == 2);
  CHECK(MirrorHolds(kCalibration));
  OptionsRecord record;
  CHECK(RecordAt(1, &record) && !RecordAt(2, &record));
  Settings loaded;
  CHECK(loaded.Init(false) && loaded.pitch_scale() == PITCH_SCALE_MAJOR);
  CHECK(SameCalibration(loaded, kCalibration));
}

// The journal fills, then one compaction starts it over.
void TestSector14Full() {
  test_checker.Start("TestSector14Full");
  CHECK(kRecordSlots == 2046);
  Setup(kCalibration, 0);
  Settings s;
  CHECK(s.Init(false));
  const uint32_t erases = TestFlashErases();
  int saves = 0;
  const int first = s.chunk_storage_.next_record_index_;
  while (s.chunk_storage_.next_record_index_ + kReservedSlots <
      s.chunk_storage_.copy_end_) {
    s.set_pitch_scale(PitchScale(1 + saves % 9));
    s.SaveOptions();
    ++saves;
  }
  // The settings copies take the slots from the last down.
  CHECK(saves == s.chunk_storage_.copy_end_ - kReservedSlots - first);
  CHECK(TestFlashErases() == erases);
  Settings full;
  CHECK(full.Init(false));
  CHECK(full.pitch_scale() == s.pitch_scale());
  s.set_pitch_scale(PITCH_SCALE_SHRI);
  Keep(kCalibration, kCalibration);
  s.SaveOptions();
  CHECK(Release());
  // The settings sector first, carrying the record, then the mirror sector.
  CHECK(TestFlashErases() == erases + 2);
  CHECK(s.chunk_storage_.next_record_index_ == 2);
  CHECK(MirrorHolds(kCalibration));
  Settings loaded;
  CHECK(loaded.Init(false) && loaded.pitch_scale() == PITCH_SCALE_SHRI);
}

// Cut each compaction operation. Preserve usable calibration and load
// either the previous saved options or the new options.
void TestInterruptedCompaction() {
  test_checker.Start("TestInterruptedCompaction");
  int steps = 0;
  {
    Settings s;
    CompactionPending(&s);
    s.set_output_limiter_mode(OUTPUT_LIMITER_OFF);
    const uint32_t operations = test_writes + TestFlashErases();
    CHECK(s.SaveOptions());
    steps = int(test_writes + TestFlashErases() - operations);
  }
  CHECK(steps > 7);
  for (int cut = 0; cut <= steps; ++cut) {
    Settings s;
    const Saved saved = CompactionPending(&s);
    s.set_output_limiter_mode(OUTPUT_LIMITER_OFF);
    Keep(kCalibration, kCalibration);
    TestFlashBudget() = cut;
    s.SaveOptions();
    TestFlashBudget() = -1;
    CHECK(Release());
    Settings loaded;
    CHECK(loaded.Init(false));  // Never the factory test.
    CHECK(!loaded.write_locked());
    CHECK(SameCalibration(loaded, kCalibration));
    CHECK(SameState(loaded, saved));
    CHECK(SameOptions(loaded, saved) ||
        (loaded.output_limiter_mode() == OUTPUT_LIMITER_OFF &&
            loaded.pitch_scale() == s.pitch_scale()));
    CHECK(cut > 0 || SameOptions(loaded, saved));
    CHECK(cut < steps || loaded.output_limiter_mode() == OUTPUT_LIMITER_OFF);
    // Saves work again, and repeated boots change nothing.
    loaded.set_pitch_scale(PITCH_SCALE_MINOR);
    loaded.SaveState();
    Settings again;
    CHECK(again.Init(false) && !again.write_locked());
    CHECK(again.pitch_scale() == PITCH_SCALE_MINOR);
    CHECK(SameCalibration(again, kCalibration));
    CHECK(MirrorHolds(kCalibration));
  }
}

void TestPartialOptionsErase() {
  test_checker.Start("TestPartialOptionsErase");
  for (int slot = 1; slot <= 3; ++slot) {
    Settings s;
    const Saved saved = CompactionPending(&s);
    s.set_pitch_scale(PITCH_SCALE_SHRI);
    const uint32_t address = RecordChunk(slot);
    TestFlash().partial_erase_word = address;
    const uint32_t erases = TestFlashErases();
    Keep(kCalibration, kCalibration);
    s.SaveOptions();
    CHECK(Release());
    // The settings sector's rewrite carrying the record, then the erase.
    CHECK(TestFlashErases() == erases + 2);
    CHECK(HoldsCalibration(kSector, kCalibration));
    CHECK(HoldsCalibration(kMirror, kCalibration));
    CHECK(!TestFlash().partial_erase_word);
    TestFlashBudget() = -1;

    // The older slots left standing never count: the carried record, the
    // last saved, loads (#447).
    Settings loaded;
    CHECK(loaded.Init(false) && !loaded.write_locked());
    CHECK(SameCalibration(loaded, kCalibration));
    CHECK(SameState(loaded, saved));
    CHECK(SameOptions(loaded, saved));
  }
}

void TestRefuseUnusableRewrite() {
  test_checker.Start("TestRefuseUnusableRewrite");
  Setup(kCalibration, 5);
  Settings s;
  CHECK(s.Init(false));
  PersistentData wild = kCalibration;
  wild.adc_calibration[CV_ADC_CHANNEL_SHAPE].scale = 0.0f;
  PokeChunk(kSector, PersistentData::tag, &wild, sizeof(wild));
  PokeChunk(kMirror, PersistentData::tag, &wild, sizeof(wild));
  *s.mutable_persistent_data() = wild;
  Take(&snapshot);
  CHECK(!s.chunk_storage_.RewriteSector());
  CHECK(Unchanged(snapshot));
}

// Rules 3, 6 and 7: the mirror sector is erased only to copy the settings
// sector's calibration, read from flash, usable and the one in use.
void TestCompactionGuards() {
  test_checker.Start("TestCompactionGuards");
  PersistentData wild = kCalibration;
  wild.adc_calibration[CV_ADC_CHANNEL_PITCH].scale *= 1.5f;
  const PersistentData recalibrated = Calibration(-0.05f);
  for (int fault = 0; fault < 6; ++fault) {
    Settings s;
    CompactionPending(&s);
    static uint8_t mirror[kSectorSize];
    if (fault == 4) {
      // Unusable in both copies: boot locks writes.
      wild.adc_calibration[CV_ADC_CHANNEL_PITCH].scale = 0.0f;
      Setup(kCalibration, 5);
      PokeChunk(kSector, PersistentData::tag, &wild, sizeof(wild));
      PokeChunk(kMirror, PersistentData::tag, &wild, sizeof(wild));
      CHECK(s.Init(false) && s.write_locked());
      CHECK(SameCalibration(s, Factory()));
      s.chunk_storage_.next_record_index_ = 0xffff;
    } else if (fault == 5) {
      // Calibration became implausible in RAM and flash after an unlocked boot.
      wild.adc_calibration[CV_ADC_CHANNEL_PITCH].scale = -180.0f;
      PokeChunk(kSector, PersistentData::tag, &wild, sizeof(wild));
      *s.mutable_persistent_data() = wild;
    } else if (fault == 0) {
      TestFlashDamage(kSector + 32);  // Unreadable.
    } else if (fault == 1) {
      PokeChunk(kSector, PersistentData::tag, &wild, sizeof(wild));
    } else if (fault == 2) {
      // Factory values the boot couldn't replace with the mirror's.
      const PersistentData factory = Factory();
      Blank(kSector, kSectorSize);
      PokeChunk(kSector, PersistentData::tag, &factory, sizeof(factory));
      TestFlashBudget() = 0;
      CHECK(s.Init(false));
      TestFlashBudget() = -1;
      CHECK(SameCalibration(s, kCalibration));
    } else {
      // A new calibration in RAM, not saved yet.
      memcpy(s.mutable_persistent_data()->adc_calibration,
          recalibrated.adc_calibration, sizeof(recalibrated.adc_calibration));
    }
    Peek(mirror, kMirror, kSectorSize);
    const uint32_t erases = TestFlashErases();
    s.set_output_limiter_mode(OUTPUT_LIMITER_OFF);
    s.SaveOptions();
    CHECK(TestFlashErases() == erases);
    static uint8_t now[kSectorSize];
    Peek(now, kMirror, kSectorSize);
    CHECK(!memcmp(now, mirror, kSectorSize));
    CHECK(MirrorHolds(fault == 4 ? wild : kCalibration));
    CHECK(s.chunk_storage_.record_pending());  // Held in RAM.
    TestFlashRepairAll();
  }
  // A stale mirror (stock recalibrated after a downgrade) is refreshed from
  // the settings sector before the next record.
  Setup(kCalibration, 5);
  const Saved saved = Setup(kCalibration, 5);
  uint8_t chunk[kCalibrationChunk];
  PokeChunk(kSector, PersistentData::tag, &recalibrated, sizeof(recalibrated));
  Peek(chunk, kSector, sizeof(chunk));
  Settings s;
  CHECK(s.Init(false));
  CHECK(SameCalibration(s, recalibrated));
  CHECK(SameOptions(s, saved));
  const uint32_t erases = TestFlashErases();
  s.set_output_limiter_mode(OUTPUT_LIMITER_OFF);
  Keep(recalibrated, recalibrated);
  s.SaveOptions();
  CHECK(Release());
  CHECK(TestFlashErases() == erases + 1);
  CHECK(MirrorHolds(recalibrated));
  Settings loaded;
  CHECK(loaded.Init(false));
  CHECK(loaded.output_limiter_mode() == OUTPUT_LIMITER_OFF);
}

// After an interrupted rewrite, a stock-storage firmware rewrites the
// settings sector with the factory values. Their exact values are never a
// module's own: the mirror's calibration comes back.
void TestFactoryCaliGuard() {
  test_checker.Start("TestFactoryCaliGuard");
  const PersistentData factory = Factory();
  const Saved saved = Setup(kCalibration, 5);
  PokeChunk(kSector, PersistentData::tag, &factory, sizeof(factory));
  Settings s;
  Keep(kCalibration, kCalibration);
  CHECK(s.Init(false));
  CHECK(Release());
  CHECK(!s.write_locked());
  CHECK(SameCalibration(s, kCalibration));
  CHECK(SameState(s, saved) && SameOptions(s, saved));
  CHECK(HoldsCalibration(kSector, kCalibration));
  // Factory values in both, as on a new or repaired module: kept, and
  // nothing written at each boot.
  Wipe();
  Settings fresh;
  fresh.Init(false);
  Take(&snapshot);
  Settings again;
  CHECK(again.Init(false) && SameCalibration(again, factory));
  CHECK(Unchanged(snapshot));
}

// Sector 15 checksum-valid but out of range, a usable mirror, the boot's
// restore refused, then a recalibration cut at every step: a usable
// calibration is never lost.
void TestRule6ImplausibleSector15() {
  test_checker.Start("TestRule6ImplausibleSector15");
  PersistentData wild = kCalibration;
  wild.adc_calibration[CV_ADC_CHANNEL_SHAPE].offset *= 2.0f;
  const PersistentData recalibrated = Calibration(-0.1f);
  for (int cut = 0; cut <= 40; ++cut) {
    Setup(kCalibration, 5);
    PokeChunk(kSector, PersistentData::tag, &wild, sizeof(wild));
    Settings s;
    TestFlashBudget() = 0;
    CHECK(s.Init(false));
    TestFlashBudget() = -1;
    CHECK(SameCalibration(s, kCalibration));
    memcpy(s.mutable_persistent_data()->adc_calibration,
        recalibrated.adc_calibration, sizeof(recalibrated.adc_calibration));
    Keep(kCalibration, recalibrated);
    TestFlashBudget() = cut;
    s.SavePersistentData();
    TestFlashBudget() = -1;
    CHECK(Release());
    Settings loaded;
    CHECK(loaded.Init(false) && !loaded.write_locked());
    CHECK(SameCalibration(loaded, kCalibration) ||
        SameCalibration(loaded, recalibrated));
    CHECK(cut < 40 || SameCalibration(loaded, recalibrated));
    Settings again;
    CHECK(again.Init(false) && !again.write_locked());
    CHECK(SameCalibration(again, loaded.persistent_data()));
  }
}

// SEED at power-up resets the options too: appended when a slot is free,
// otherwise through a guarded compaction.
void TestRecoveryResetsOptions() {
  test_checker.Start("TestRecoveryResetsOptions");
  const Saved defaults = Defaults();
  for (int journal = 0; journal < 3; ++journal) {
    Settings s;
    if (journal == 0) {
      Setup(kCalibration, 5);
    } else if (journal == 1) {
      CompactionPending(&s);  // A torn next slot.
    } else {
      Setup(kCalibration, 0);
      CHECK(s.Init(false));
      while (s.chunk_storage_.next_record_index_ + kReservedSlots <
          s.chunk_storage_.copy_end_) {
        s.set_pitch_scale(PitchScale(1 + s.pitch_scale() % 9));
        s.SaveOptions();
      }
    }
    const uint32_t erases = TestFlashErases();
    Settings reset;
    Keep(kCalibration, kCalibration);
    CHECK(reset.Init(true));
    CHECK(Release());
    CHECK(TestFlashErases() == erases + (journal ? 2 : 1));
    CHECK(SameOptions(reset, defaults) && SameState(reset, defaults));
    CHECK(SameCalibration(reset, kCalibration));
    CHECK(MirrorHolds(kCalibration));
    Settings loaded;
    CHECK(loaded.Init(false) && SameOptions(loaded, defaults));
  }
}

// A calibration out of range never replaces a usable one: the save keeps
// the stored calibration, in RAM too, and the states go on saving.
void TestImplausibleSaveKept() {
  test_checker.Start("TestImplausibleSaveKept");
  PersistentData wild = kCalibration;
  wild.adc_calibration[CV_ADC_CHANNEL_SIZE].offset *= 2.0f;
  for (int cut = 0; cut <= 13; ++cut) {
    Setup(kCalibration, 5);
    Settings s;
    CHECK(s.Init(false));
    *s.mutable_persistent_data() = wild;
    Keep(kCalibration, kCalibration);
    TestFlashBudget() = cut;
    s.SavePersistentData();
    TestFlashBudget() = -1;
    CHECK(Release());
    CHECK(SameCalibration(s, kCalibration));
    s.mutable_state()->gain = 33;
    s.SaveState();
    Settings loaded;
    CHECK(loaded.Init(false) && SameCalibration(loaded, kCalibration));
    CHECK(loaded.state().gain == 33);
  }
}

// SEED at power-up over a settings sector without states, blank or with the
// calibration alone: the options reset too.
void TestRecoveryRestoredStorage() {
  test_checker.Start("TestRecoveryRestoredStorage");
  const Saved defaults = Defaults();
  for (int blank = 0; blank < 2; ++blank) {
    Setup(kCalibration, 5);
    Blank(blank ? kSector : StateChunk(1),
        blank ? kSectorSize : kSectorSize - kCalibrationChunk);
    Settings reset;
    Keep(kCalibration, kCalibration);
    CHECK(reset.Init(true));
    CHECK(Release());
    CHECK(SameOptions(reset, defaults) && SameCalibration(reset, kCalibration));
    Settings loaded;
    CHECK(loaded.Init(false) && SameOptions(loaded, defaults));
  }
}

// The record refused after a mirror rewrite: the calibration save goes on,
// and the next options save puts the record back.
int refused_after = -1;

void RefuseOnce() {
  if (refused_after > 0 && --refused_after == 0) {
    TestFlashFailures() = kFlashAttempts;  // Every retry of its first word.
  }
  CheckKept();
}

void TestRecordAppendRefused() {
  test_checker.Start("TestRecordAppendRefused");
  const PersistentData recalibrated = Calibration(-0.1f);
  const Saved saved = Setup(kCalibration, 5);
  Settings s;
  CHECK(s.Init(false));
  memcpy(s.mutable_persistent_data()->adc_calibration,
      recalibrated.adc_calibration, sizeof(recalibrated.adc_calibration));
  Keep(kCalibration, recalibrated);
  TestFlash().after_operation = &RefuseOnce;
  // After the mirror refuses its new record, restore the carried record
  // before the next settings-sector erase.
  refused_after = 13;
  s.SavePersistentData();
  CHECK(refused_after == 0);
  CHECK(Release());
  CHECK(s.chunk_storage_.next_state_chunk_index_ == 2);
  CHECK(HoldsCalibration(kSector, recalibrated) && MirrorHolds(recalibrated));
  s.SaveOptions();
  CHECK(!s.chunk_storage_.record_pending());
  Settings loaded;
  CHECK(loaded.Init(false) && SameOptions(loaded, saved));
  CHECK(SameCalibration(loaded, recalibrated));
}

// Saves refused for a low supply keep the options in RAM; the next save
// once it is back writes them.
void TestRecordLowSupply() {
  test_checker.Start("TestRecordLowSupply");
  TestFlashPowerUp();
  const Saved saved = Setup(kCalibration, 5);
  Settings s;
  CHECK(s.Init(false));
  Take(&snapshot);
  TestFlash().supply_low = true;
  s.set_pitch_scale(PITCH_SCALE_PELOG);
  s.SaveOptions();
  s.SaveState();
  CHECK(Unchanged(snapshot));
  Settings unchanged;
  TestFlash().supply_low = false;
  CHECK(unchanged.Init(false) && SameOptions(unchanged, saved));
  s.SaveState();
  Settings loaded;
  CHECK(loaded.Init(false) && loaded.pitch_scale() == PITCH_SCALE_PELOG);
  CHECK(TestFlash().low_supply_writes == 0);
}

// Hidden width and diffusion edits, the CV target and its clearing, a
// Plaits bank or page commit: each survives a reboot.
void TestGesturePersistence() {
  test_checker.Start("TestGesturePersistence");
  Setup(kCalibration, 0);
  Settings s;
  CHECK(s.Init(false));
  s.set_stereo_width(150);
  s.SaveState();
  s.set_diffusion(0.5f);
  s.SaveState();
  s.set_diffusion_assigned(true);
  s.SaveState();
  Settings loaded;
  CHECK(loaded.Init(false));
  CHECK(loaded.stereo_width() == 150 && loaded.diffusion_assigned());
  CHECK(loaded.FeatureValue(FEATURE_DIFFUSION) == s.FeatureValue(
      FEATURE_DIFFUSION));
  CHECK(!loaded.state().assignable_cv_destination);
  loaded.set_width_assigned(true);
  loaded.SaveState();
  CHECK(s.Init(false) && s.width_assigned());
  // Stock routing on [A] clears the target.
  s.set_width_assigned(false);
  s.mutable_state()->assignable_cv_destination = 3;
  s.SaveState();
  CHECK(loaded.Init(false) && !loaded.width_assigned());
  CHECK(loaded.state().assignable_cv_destination == 3);
  // A page commit or [A] toggle saves the options alone.
  const uint32_t writes = test_writes;
  loaded.SetFeatureValue(FEATURE_SEED_LATCH, 3);
  loaded.SetFeatureValue(FEATURE_BRIGHTNESS, 2);
  loaded.SaveOptions();
  CHECK(test_writes == writes + 2);
  CHECK(s.Init(false));
  CHECK(s.FeatureValue(FEATURE_SEED_LATCH) == 3);
  CHECK(s.FeatureValue(FEATURE_BRIGHTNESS) == 2);
}

void FullByteDefaults(
    uint8_t* block, uint8_t width, uint8_t diffusion, ProfileState state) {
  ProfileTemplate(block);
  for (int i = 0; i < block[5]; ++i) {
    uint8_t* entry = block + 16 + i * 6;
    if (entry[0] == FEATURE_WIDTH || entry[0] == FEATURE_DIFFUSION) {
      entry[1] = state;
      entry[2] = entry[0] == FEATURE_WIDTH ? width : diffusion;
      if (state == PROFILE_FIXED) {
        entry[4] = 0;
      }
    }
  }
  ProfileChecksum(block);
}

void TestFullByteProfileDefaults() {
  test_checker.Start("TestFullByteProfileDefaults");
  uint8_t a[kProfileSize];
  uint8_t b[kProfileSize];
  FullByteDefaults(a, 17, 199, PROFILE_ADJUSTABLE);
  FullByteDefaults(b, 70, 99, PROFILE_ADJUSTABLE);
  for (int edited = 0; edited < 4; ++edited) {
    Wipe();
    Settings s;
    s.Init(false, a);
    CHECK(s.stereo_width() == 17);
    CHECK(s.FeatureValue(FEATURE_DIFFUSION) == 199);
    if (edited & 1) {
      s.set_stereo_width(17);
    }
    if (edited & 2) {
      s.set_diffusion(1.0f);
    }
    s.SaveState();
    Settings loaded;
    CHECK(loaded.Init(false, b));
    CHECK(loaded.stereo_width() == ((edited & 1) ? 17 : 70));
    CHECK(loaded.FeatureValue(FEATURE_DIFFUSION) == ((edited & 2) ? 255 : 99));
    loaded.SaveOptions();
    CHECK(s.Init(false, a));
    CHECK(s.stereo_width() == 17);
    CHECK(s.FeatureValue(FEATURE_DIFFUSION) == ((edited & 2) ? 255 : 199));
  }
}

void TestFullByteDefaultsThroughFixedProfile() {
  test_checker.Start("TestFullByteDefaultsThroughFixedProfile");
  uint8_t a[kProfileSize];
  uint8_t b[kProfileSize];
  uint8_t fixed[kProfileSize];
  FullByteDefaults(a, 17, 199, PROFILE_ADJUSTABLE);
  FullByteDefaults(b, 70, 99, PROFILE_ADJUSTABLE);
  FullByteDefaults(fixed, 34, 117, PROFILE_FIXED);
  Wipe();
  Settings s;
  s.Init(false, a);
  s.SaveState();
  Settings loaded;
  CHECK(loaded.Init(false, fixed) && !loaded.profile_locked());
  CHECK(loaded.stereo_width() == 34);
  CHECK(loaded.FeatureValue(FEATURE_DIFFUSION) == 117);
  loaded.SaveOptions();
  CHECK(s.Init(false, fixed));
  s.SaveOptions();
  CHECK(loaded.Init(false, b));
  CHECK(loaded.stereo_width() == 70);
  CHECK(loaded.FeatureValue(FEATURE_DIFFUSION) == 99);
}

void TestEarlierFullByteOptions() {
  test_checker.Start("TestEarlierFullByteOptions");
  uint8_t a[kProfileSize];
  uint8_t b[kProfileSize];
  FullByteDefaults(a, 17, 199, PROFILE_ADJUSTABLE);
  FullByteDefaults(b, 70, 99, PROFILE_ADJUSTABLE);
  Wipe();
  Settings s;
  s.Init(false, a);
  s.SaveState();
  OptionsRecord legacy = s.record_;
  legacy.amount_overrides = 0xff;
  legacy.values[18 - 8] = 127;
  PokeChunk(RecordChunk(2), OptionsRecord::tag, &legacy, sizeof(legacy));

  Settings next_profile;
  CHECK(next_profile.Init(false, b));
  CHECK(next_profile.stereo_width() == 70);
  CHECK(next_profile.FeatureValue(FEATURE_DIFFUSION) == 99);

  Settings same_profile;
  CHECK(same_profile.Init(false, a));
  CHECK(same_profile.stereo_width() == 127);
  CHECK(same_profile.FeatureValue(FEATURE_DIFFUSION) == 199);
  same_profile.SaveOptions();
  CHECK(next_profile.Init(false, b));
  CHECK(next_profile.stereo_width() == 127);
  CHECK(next_profile.FeatureValue(FEATURE_DIFFUSION) == 99);
}

// Beta 2 and 3 after a downgrade: their state saves leave the record, which
// wins at the next upgrade; their recalibration erases it.
void TestEarlierFirmware() {
  test_checker.Start("TestEarlierFirmware");
  const Saved defaults = Defaults();
  for (int recalibrate = 0; recalibrate < 2; ++recalibrate) {
    const Saved saved = Setup(kCalibration, 5);
    // Beta 3 appends its packed state: other options, marker 0xc1.
    State beta3 = saved.state;
    beta3.gain = 99;
    const uint8_t packed[] = { 0x92, 0x91, 0x12, 0x22, 200, 0x91,
        1, 180, 0x91, 0x92, 0x9e, 0x95, 0x93, 0xc1 };
    memcpy(beta3.padding, packed, sizeof(packed));
    PokeChunk(StateChunk(7), State::tag, &beta3, sizeof(beta3));
    const PersistentData recalibrated = Calibration(-0.05f);
    if (recalibrate) {
      // As its mirror rewrite does: the new calibration alone.
      Blank(kMirror, kSectorSize);
      PokeChunk(kMirror, PersistentData::tag, &recalibrated,
          sizeof(recalibrated));
      Blank(kSector, kSectorSize);
      PokeChunk(kSector, PersistentData::tag, &recalibrated,
          sizeof(recalibrated));
      PokeChunk(StateChunk(1), State::tag, &beta3, sizeof(beta3));
    }
    Settings s;
    CHECK(s.Init(false));
    CHECK(s.state().gain == 99);
    for (size_t i = 0; i < sizeof(s.state().padding); ++i) {
      CHECK(!s.state().padding[i]);
    }
    CHECK(SameOptions(s, recalibrate ? defaults : saved));
    CHECK(SameCalibration(s, recalibrate ? recalibrated : kCalibration));
  }
}

// A firmware never writes a tag other than STAT after the calibration in
// the settings sector, through options, states, compaction and
// recalibration.
void TestNoForeignTagInSector15() {
  test_checker.Start("TestNoForeignTagInSector15");
  Settings s;
  CompactionPending(&s);
  for (int i = 0; i < 40; ++i) {
    s.set_pitch_scale(PitchScale(i % 10));
    s.SaveOptions();
    s.mutable_state()->gain = uint8_t(i);
    s.SaveState();
  }
  memcpy(s.mutable_persistent_data()->adc_calibration,
      Calibration(-0.02f).adc_calibration, sizeof(PersistentData().
          adc_calibration));
  s.SavePersistentData();
  s.SaveState();
  for (int i = 1; i <= kStateChunks; ++i) {
    uint32_t tag;
    Peek(&tag, StateChunk(i), sizeof(tag));
    CHECK(tag == State::tag || tag == 0xffffffff);
  }
}

// Foreign records, kept from the study (STUDY.md): in the settings sector
// stock firmware programs over them; in the mirror sector it never reads
// them.
const uint32_t kForeignTag = 0x5a52445a;

void PutForeign(uint32_t address, size_t payload_size, uint8_t fill) {
  uint8_t payload[56];
  memset(payload, fill, payload_size);
  PokeChunk(address, kForeignTag, payload, uint16_t(payload_size));
}

void QuietExit(int) {
  _exit(1);
}

bool StockInit(PersistentData* data, State* state, StockStorage* stock) {
  memset(data, 0, sizeof(*data));
  memset(state, 0, sizeof(*state));
  return stock->Init(data, state);
}

bool SameCal(const PersistentData& a, const PersistentData& b) {
  return !memcmp(a.adc_calibration, b.adc_calibration,
      sizeof(a.adc_calibration));
}

State StateAt(int index) {
  State s;
  Peek(&s, StateChunk(index) + 8, sizeof(s));
  return s;
}

// A destination stock or tuneup chose over a width or diffusion target
// wins on return; stock left at FEEDBACK can't be told apart.
void TestStockAssignmentReturns() {
  test_checker.Start("TestStockAssignmentReturns");
  for (int target = 1; target <= 2; ++target) {
    for (int destination = 0; destination <= 3; ++destination) {
      Setup(kCalibration, 2);
      Settings s;
      CHECK(s.Init(false));
      s.set_stereo_width(150);
      s.set_diffusion(0.5f);
      s.mutable_state()->assignable_cv_destination = 2;
      s.set_width_assigned(target == 1);
      s.set_diffusion_assigned(target == 2);
      s.SaveState();
      PersistentData data;
      State state;
      StockStorage stock;
      CHECK(StockInit(&data, &state, &stock));
      CHECK(state.assignable_cv_destination == 0);
      state.assignable_cv_destination = destination;
      state.assignable_cv_amount[1] = 77;
      stock.SaveState();
      Settings back;
      CHECK(back.Init(false));
      CHECK(back.state().assignable_cv_destination == destination);
      CHECK(back.cv_target_ == (destination ? 0 : target));
      CHECK(back.state().assignable_cv_amount[1] == 77);
      // The next save keeps it.
      back.mutable_state()->gain = 9;
      back.SaveState();
      CHECK(!back.options_refused());
      Settings again;
      CHECK(again.Init(false));
      CHECK(again.state().assignable_cv_destination == destination);
      CHECK(again.cv_target_ == (destination ? 0 : target));
      CHECK(again.stored_record_.cv_target == (destination ? 0 : target));
    }
  }
}

// A target record refused while the State saves: REVERB stays whole, and
// [A] blinks until a later save lands both.
void TestRefusedTargetRecord() {
  test_checker.Start("TestRefusedTargetRecord");
  Setup(kCalibration, 2);
  Settings s;
  CHECK(s.Init(false));
  s.set_stereo_width(150);
  s.mutable_state()->assignable_cv_destination = 2;
  s.SaveState();
  CHECK(s.Init(false));
  s.chunk_storage_.compaction_failed_ = true;
  TestFlash().refused_word = RecordChunk(s.chunk_storage_.next_record_index_);
  s.set_width_assigned(true);
  s.SaveState();
  CHECK(s.options_refused());
  s.SaveState();
  CHECK(s.options_refused());
  // A calibration save keeps the saved destination too.
  s.SavePersistentData();
  TestFlash().refused_word = 0;
  Settings loaded;
  CHECK(loaded.Init(false) && !loaded.cv_target_);
  CHECK(loaded.state().assignable_cv_destination == 2);
  s.chunk_storage_.compaction_failed_ = false;
  s.SaveState();
  CHECK(!s.options_refused());
  CHECK(loaded.Init(false) && loaded.width_assigned());
  // The record lands, the State doesn't: an options save keeps the cue.
  bool found = false;
  for (int budget = 1; budget < 8 && !found; ++budget) {
    Setup(kCalibration, 2);
    Settings t;
    CHECK(t.Init(false));
    t.set_stereo_width(150);
    t.mutable_state()->assignable_cv_destination = 2;
    t.SaveState();
    t.set_width_assigned(true);
    TestFlashBudget() = budget;
    t.SaveState();
    TestFlashBudget() = -1;
    Settings b;
    CHECK(b.Init(false));
    if (b.state().assignable_cv_destination == 2 &&
        t.chunk_storage_.Loads(t.record_)) {
      found = true;
      CHECK(t.options_refused());
      CHECK(!t.SaveOptions());
      CHECK(t.options_refused());
      // A calibration save refused for low supply keeps the cue.
      TestFlash().supply_low = true;
      t.SavePersistentData();
      TestFlash().supply_low = false;
      CHECK(t.options_refused());
    }
  }
  CHECK(found);
  // Custom amounts over a target, the State skipped for low supply, then a
  // calibration save: the destination masks the held target, [A] goes quiet.
  Setup(kCalibration, 2);
  Settings u;
  CHECK(u.Init(false));
  u.set_stereo_width(150);
  u.set_width_assigned(true);
  u.SaveState();
  u.set_width_assigned(false);
  u.mutable_state()->assignable_cv_destination = 3;
  TestFlash().supply_low = true;
  u.SaveState();
  u.set_pitch_scale(PITCH_SCALE_PELOG);
  u.SaveOptions();
  TestFlash().supply_low = false;
  CHECK(u.options_refused());
  CHECK(u.SavePersistentData());
  CHECK(!u.options_refused());
  Settings c;
  CHECK(c.Init(false) && !c.cv_target_);
  CHECK(c.state().assignable_cv_destination == 3);
  CHECK(c.pitch_scale() == PITCH_SCALE_PELOG);
  // The same, then a State save whose writes run out.
  for (int budget = 1; budget < 12; ++budget) {
    Setup(kCalibration, 2);
    Settings v;
    CHECK(v.Init(false));
    v.set_stereo_width(150);
    v.set_width_assigned(true);
    v.SaveState();
    v.set_width_assigned(false);
    v.mutable_state()->assignable_cv_destination = 3;
    TestFlash().supply_low = true;
    v.SaveState();
    v.set_pitch_scale(PITCH_SCALE_PELOG);
    v.SaveOptions();
    TestFlash().supply_low = false;
    TestFlashBudget() = budget;
    v.SaveState();
    TestFlashBudget() = -1;
    // [A] blinks exactly while a reboot loads other settings.
    Settings w;
    CHECK(w.Init(false));
    const bool same = w.state().assignable_cv_destination == 3 && \
        !w.cv_target_ && w.pitch_scale() == PITCH_SCALE_PELOG;
    if (!CHECK(v.unsaved() == !same)) {
      printf("  budget %d\n", budget);
    }
  }
}

// FEEDBACK over a target stock masked with REVERB, the record refused and
// the State landing: REVERB until both land, never the old target.
void TestRefusedFeedbackRecord() {
  test_checker.Start("TestRefusedFeedbackRecord");
  for (int target = 1; target <= 2; ++target) {
    // FEEDBACK, or custom amounts that mask the target as REVERB did.
    for (int destination = 0; destination <= 3; destination += 3) {
      Setup(kCalibration, 2);
      Settings s;
      CHECK(s.Init(false));
      s.set_stereo_width(150);
      s.set_diffusion(0.5f);
      s.set_width_assigned(target == 1);
      s.set_diffusion_assigned(target == 2);
      s.SaveState();
      PersistentData data;
      State state;
      StockStorage stock;
      CHECK(StockInit(&data, &state, &stock));
      state.assignable_cv_destination = 2;
      stock.SaveState();
      Settings t;
      CHECK(t.Init(false) && !t.cv_target_);
      t.chunk_storage_.compaction_failed_ = true;
      TestFlash().refused_word = RecordChunk(
          t.chunk_storage_.next_record_index_);
      t.mutable_state()->assignable_cv_destination = destination;
      t.SaveState();
      // [A] blinks while a reboot keeps REVERB over FEEDBACK.
      CHECK(t.options_refused() == !destination);
      // Also after a retry of the options alone.
      CHECK(t.SaveOptions() == bool(destination));
      CHECK(t.options_refused() == !destination);
      t.SavePersistentData();
      CHECK(t.options_refused() == !destination);
      TestFlash().refused_word = 0;
      Settings b;
      CHECK(b.Init(false) && !b.cv_target_);
      CHECK(b.state().assignable_cv_destination == (destination ? 3 : 2));
      t.chunk_storage_.compaction_failed_ = false;
      t.SaveState();
      CHECK(!t.options_refused());
      Settings c;
      CHECK(c.Init(false) && !c.cv_target_);
      CHECK(c.state().assignable_cv_destination == destination);
    }
  }
  // From REVERB with no target, FEEDBACK lands though the record is refused.
  Setup(kCalibration, 2);
  Settings s;
  CHECK(s.Init(false));
  s.mutable_state()->assignable_cv_destination = 2;
  s.SaveState();
  CHECK(s.Init(false) && s.record_durable_);
  s.chunk_storage_.compaction_failed_ = true;
  TestFlash().refused_word = RecordChunk(s.chunk_storage_.next_record_index_);
  s.mutable_state()->assignable_cv_destination = 0;
  s.set_pitch_scale(PITCH_SCALE_PELOG);
  s.SaveState();
  TestFlash().refused_word = 0;
  Settings b;
  CHECK(b.Init(false) && !b.cv_target_);
  CHECK(!b.state().assignable_cv_destination);
}

void TestStockForeignInSector15() {
  test_checker.Start("TestStockForeignInSector15");
  // S1: after the newest State, stock's next save programs over it.
  const size_t payloads[] = { 24, 56, 0 };  // 0: the control.
  for (int k = 0; k < 3; ++k) {
    Setup(kCalibration, 5);
    const State newest = StateAt(6);
    if (payloads[k]) {
      PutForeign(StateChunk(7), payloads[k], 0x5a);
    }
    PersistentData data;
    State state;
    StockStorage stock;
    CHECK(StockInit(&data, &state, &stock) && SameCal(data, kCalibration));
    CHECK(!memcmp(&state, &newest, sizeof(State)));
    const uint32_t overwrites = TestFlashOverwrites();
    state.gain = 200;
    stock.SaveState();
    PersistentData d2;
    State s2;
    StockStorage again;
    CHECK(StockInit(&d2, &s2, &again) && SameCal(d2, kCalibration));
    CHECK((TestFlashOverwrites() - overwrites) == (payloads[k] ? 1u : 0u));
    CHECK((s2.gain == 200) == !payloads[k]);
  }
  // S2: an overwritten word left uncorrectable faults stock's boot.
  for (int k = 0; k < 2; ++k) {
    Setup(kCalibration, 5);
    if (k) {
      TestFlashDamage(StateChunk(7));
    }
    const pid_t pid = fork();
    if (pid == 0) {
      TestFlashGuard(&QuietExit);
      PersistentData d;
      State st;
      StockStorage stock;
      StockInit(&d, &st, &stock);
      _exit(0);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    CHECK((!WIFEXITED(status) || WEXITSTATUS(status) != 0) == (k == 1));
    TestFlashRepairAll();
  }
  // S3: a newer State after it is never read.
  for (int k = 0; k < 2; ++k) {
    Setup(kCalibration, 5);
    State newer = StateAt(6);
    newer.gain = 123;
    if (k) {
      PutForeign(StateChunk(7), 24, 0x5a);
    }
    PokeChunk(StateChunk(k ? 8 : 7), State::tag, &newer, sizeof(newer));
    PersistentData d;
    State st;
    StockStorage stock;
    CHECK(StockInit(&d, &st, &stock) && SameCal(d, kCalibration));
    CHECK((st.gain == 123) == (k == 0));
  }
  // S4: directly after the calibration, stock's Init fails: factory test.
  for (int k = 0; k < 2; ++k) {
    Setup(kCalibration, 0);
    if (k) {
      Blank(StateChunk(1), kSectorSize - kCalibrationChunk);
      PutForeign(StateChunk(1), 24, 0x5a);
    }
    PersistentData d;
    State st;
    StockStorage stock;
    CHECK(StockInit(&d, &st, &stock) == (k == 0));
    PersistentData d2;
    State s2;
    StockStorage again;
    CHECK(StockInit(&d2, &s2, &again) && SameCal(d2, kCalibration));
  }
  // D1: this firmware loads the newest State and rewrites the sector.
  for (int k = 0; k < 2; ++k) {
    Setup(kCalibration, 5);
    if (k) {
      PutForeign(StateChunk(7), 24, 0x5a);
    }
    Settings s;
    CHECK(s.Init(false) && SameCalibration(s, kCalibration));
    const uint32_t erases = TestFlashErases();
    const uint32_t overwrites = TestFlashOverwrites();
    s.mutable_state()->gain = 201;
    s.SaveState();
    CHECK(TestFlashOverwrites() == overwrites);
    CHECK(TestFlashErases() - erases == (k ? 1u : 0u));
    Settings loaded;
    CHECK(loaded.Init(false) && loaded.state().gain == 201);
    CHECK(MirrorHolds(kCalibration));
  }
  TestFlash().wide_sectors = 0;  // Stock names sector 15 to the HAL.
}

void TestRecordsInMirrorSector() {
  test_checker.Start("TestRecordsInMirrorSector");
  static uint8_t mirror[kSectorSize];
  static uint8_t now[kSectorSize];
  // a) Stock, through two of its own rewrites: the mirror sector untouched.
  const Saved saved = Setup(kCalibration, 5);
  Peek(mirror, kMirror, kSectorSize);
  {
    PersistentData d;
    State st;
    StockStorage stock;
    CHECK(StockInit(&d, &st, &stock) && SameCal(d, kCalibration));
    const uint32_t overwrites = TestFlashOverwrites();
    for (int i = 0; i < 2 * kStateChunks + 3; ++i) {
      st.gain = uint8_t(i);
      stock.SaveState();
    }
    Peek(now, kMirror, kSectorSize);
    CHECK(!memcmp(now, mirror, kSectorSize));
    CHECK(TestFlashOverwrites() == overwrites);
    PersistentData d2;
    State s2;
    StockStorage again;
    CHECK(StockInit(&d2, &s2, &again) && SameCal(d2, kCalibration));
    // b) Then this firmware: the options are still there.
    Settings s;
    CHECK(s.Init(false) && SameOptions(s, saved));
  }
  TestFlash().wide_sectors = 0;
  // b) This firmware's state saves, through a rewrite, leave it too.
  Setup(kCalibration, 5);
  Peek(mirror, kMirror, kSectorSize);
  {
    Settings s;
    CHECK(s.Init(false));
    for (int i = 0; i < kStateChunks + 3; ++i) {
      s.mutable_state()->gain = uint8_t(i);
      s.SaveState();
    }
    // Only a settings copy added, below the others at the sector's end.
    Peek(now, kMirror, kSectorSize);
    const uint32_t copies = kRecordChunk * 8;
    CHECK(!memcmp(now, mirror, kSectorSize - copies));
  }
  // c) Recalibration puts the record back after the new calibration.
  {
    const PersistentData recalibrated = Calibration(-0.05f);
    const Saved before = Setup(kCalibration, 5);
    Settings s;
    CHECK(s.Init(false));
    memcpy(s.mutable_persistent_data()->adc_calibration,
        recalibrated.adc_calibration, sizeof(recalibrated.adc_calibration));
    s.SavePersistentData();
    Settings loaded;
    CHECK(loaded.Init(false) && SameCalibration(loaded, recalibrated));
    CHECK(MirrorHolds(recalibrated) && SameOptions(loaded, before));
  }
  // d) A blank settings sector: calibration and options from the mirror.
  {
    const Saved before = Setup(kCalibration, 5);
    Blank(kSector, kSectorSize);
    Settings s;
    CHECK(s.Init(false) && !s.write_locked());
    CHECK(SameCalibration(s, kCalibration) && SameOptions(s, before));
  }
  // e) An uncorrectable record word: no unmasked read; the slots before it
  // load, and the next save compacts it away.
  for (int k = 0; k < 2; ++k) {
    const Saved before = Setup(kCalibration, 5);
    const Saved defaults = Defaults();
    Setup(kCalibration, 5);
    TestFlashDamage(RecordChunk(1 + k));
    const int violations = TestFlash().violations;
    Settings s;
    CHECK(s.Init(false) && SameCalibration(s, kCalibration));
    CHECK(SameOptions(s, k ? Of(s) : defaults));
    CHECK(k == 0 || s.output_limiter_mode() == OUTPUT_LIMITER_STOCK);
    s.set_pitch_scale(PITCH_SCALE_FIFTHS);
    s.SaveOptions();
    CHECK(TestFlash().violations == violations);
    CHECK(TestFlash().num_damaged == 0);
    Settings loaded;
    CHECK(loaded.Init(false) && loaded.pitch_scale() == PITCH_SCALE_FIFTHS);
    PersistentData d;
    State st;
    StockStorage stock;
    CHECK(StockInit(&d, &st, &stock) && SameCal(d, kCalibration));
    (void)before;
  }
  TestFlash().wide_sectors = 0;
  // f) Records without a mirrored calibration and a blank settings sector:
  // damaged, never a new module. This firmware never leaves that.
  for (int k = 0; k < 2; ++k) {
    Wipe();
    if (k) {
      PutForeign(RecordChunk(1), 24, 1);
    }
    Settings s;
    s.Init(false);
    CHECK(s.write_locked() == (k == 1));
  }
}

// A word of slot 1 that never programs: after each erase it fails again.
void StuckSlot() {
  const uint32_t address = RecordChunk(1);
  if (!TestFlashDamaged(address, address + 32)) {
    TestFlashDamage(address);
  }
}

void StuckSlotKept() {
  StuckSlot();
  CheckKept();
}

// #348: the compaction that finds a stuck slot runs once per power-up, not
// at every save. The options stay in RAM, the calibration in both sectors,
// and a cut at any step of that compaction keeps it.
void TestStuckRecordSlot() {
  test_checker.Start("TestStuckRecordSlot");
  Setup(kCalibration, 5);
  Settings s;
  CHECK(s.Init(false));
  for (int power_up = 0; power_up < 2; ++power_up) {
    Keep(kCalibration, kCalibration);
    TestFlash().after_operation = &StuckSlotKept;
    s.chunk_storage_.next_record_index_ = 0xffff;  // The next save compacts.
    const PitchScale scale = power_up ? PITCH_SCALE_PELOG : PITCH_SCALE_MINOR;
    s.set_pitch_scale(scale);
    const uint32_t erases = TestFlashErases();
    for (int i = 0; i < 20; ++i) {
      s.mutable_state()->media = i & 3;
      s.SaveState();
    }
    // The first compaction rewrites the settings sector first, carrying the
    // record; after it the mirror holds none to carry.
    CHECK(TestFlashErases() == erases + (power_up ? 3 : 4));
    CHECK(s.chunk_storage_.record_pending());
    CHECK(s.pitch_scale() == scale);
    CHECK(Release());
    CHECK(HoldsCalibration(kSector, kCalibration));
    CHECK(!MirrorHolds(kCalibration));
    TestFlash().after_operation = &StuckSlot;
    CHECK(s.Init(false) && !s.write_locked());
    CHECK(SameCalibration(s, kCalibration));
    CHECK(s.state().media == 3);
  }
  TestFlash().after_operation = NULL;
  TestFlashRepairAll();
  for (int cut = 0; cut <= 6; ++cut) {
    Setup(kCalibration, 5);
    Settings t;
    CHECK(t.Init(false));
    Keep(kCalibration, kCalibration);
    TestFlash().after_operation = &StuckSlotKept;
    t.chunk_storage_.next_record_index_ = 0xffff;
    t.set_output_limiter_mode(OUTPUT_LIMITER_OFF);
    TestFlashBudget() = cut;
    t.SaveOptions();
    TestFlashBudget() = -1;
    CHECK(Release());
    TestFlashRepairAll();
    Settings loaded;
    CHECK(loaded.Init(false) && !loaded.write_locked());
    CHECK(SameCalibration(loaded, kCalibration));
    Settings again;
    CHECK(again.Init(false) && !again.write_locked());
    CHECK(SameCalibration(again, kCalibration));
  }
}

// When mirror slot 1 is stuck, stage the carried options before erasing
// settings for a rollover or recalibration.
void TestStuckSlotRollover() {
  test_checker.Start("TestStuckSlotRollover");
  const PersistentData recalibrated = Calibration(-0.03f);
  for (int recalibrate = 0; recalibrate < 2; ++recalibrate) {
    int steps = -1;
    for (int cut = -1; cut <= steps; ++cut) {
      Setup(kCalibration, 5);
      TestFlash().refused_word = RecordChunk(1);
      Settings s;
      CHECK(s.Init(false));
      s.set_pitch_scale(PITCH_SCALE_MINOR);
      s.chunk_storage_.next_record_index_ = 0xffff;  // The next save compacts.
      s.SaveOptions();
      CHECK(s.chunk_storage_.record_pending());
      // The options in flash: the save failed, the settings sector carries
      // the ones before it.
      Settings durable;
      TestFlashBudget() = 0;
      CHECK(durable.Init(false));
      TestFlashBudget() = -1;
      const Saved saved = Of(durable);
      CHECK(!SameOptions(durable, Of(s)));
      if (!recalibrate) {
        while (s.chunk_storage_.next_state_chunk_index_ <= kStateChunks) {
          s.mutable_state()->gain = uint8_t(s.state().gain + 1);
          s.SaveState();
        }
        s.mutable_state()->media = (s.state().media + 1) & 3;
      } else {
        memcpy(s.mutable_persistent_data()->adc_calibration,
            recalibrated.adc_calibration,
            sizeof(recalibrated.adc_calibration));
      }
      Keep(kCalibration, recalibrated);
      const uint32_t operations = test_writes + TestFlashErases();
      TestFlashBudget() = cut;
      if (recalibrate) {
        s.SavePersistentData();
      } else {
        s.SaveState();
      }
      TestFlashBudget() = -1;
      CHECK(Release());
      if (cut < 0) {
        steps = int(test_writes + TestFlashErases() - operations);
        CHECK(s.chunk_storage_.next_state_chunk_index_ == 2);
        CHECK(s.chunk_storage_.staged_slot_ != 0);
      }
      TestFlash().refused_word = 0;
      Settings loaded;
      CHECK(loaded.Init(false) && !loaded.write_locked());
      CHECK(SameCalibration(loaded, kCalibration) ||
          SameCalibration(loaded, recalibrated));
      CHECK(SameOptions(loaded, saved));
      // Saves work again.
      loaded.set_pitch_scale(PITCH_SCALE_PELOG);
      loaded.mutable_state()->gain = 77;
      loaded.SaveState();
      Settings again;
      if (!CHECK(again.Init(false) &&
          again.pitch_scale() == PITCH_SCALE_PELOG &&
          again.state().gain == 77)) {
        printf("  recalibrate %d cut %d of %d\n", recalibrate, cut, steps);
      }
    }
    CHECK(steps > 8);
  }
}

// A stuck State-copy slot uses the staging area. Each interrupted
// rollover must retain the old or the new State.
void TestStuckCopySlot() {
  test_checker.Start("TestStuckCopySlot");
  int steps = -1;
  for (int cut = -1; cut <= steps; ++cut) {
    const Saved saved = Setup(kCalibration, 5);
    Settings s;
    CHECK(s.Init(false));
    TestFlash().refused_word = RecordChunk(s.chunk_storage_.copy_end_ - 1);
    while (s.chunk_storage_.next_state_chunk_index_ <= kStateChunks) {
      s.SaveState();
    }
    const State old_state = s.state();
    s.mutable_state()->media = (s.state().media + 1) & 3;
    const State new_state = s.state();
    const uint32_t operations = test_writes + TestFlashErases();
    TestFlashBudget() = cut;
    s.SaveState();
    TestFlashBudget() = -1;
    if (cut < 0) {
      steps = int(test_writes + TestFlashErases() - operations);
      CHECK(s.chunk_storage_.next_state_chunk_index_ == 2);
      CHECK(s.chunk_storage_.staged_copy_slot_ != 0);
    }
    TestFlash().refused_word = 0;
    Settings loaded;
    CHECK(loaded.Init(false) && !loaded.write_locked());
    CHECK(!memcmp(&loaded.state(), &old_state, sizeof(State)) ||
        !memcmp(&loaded.state(), &new_state, sizeof(State)));
    CHECK(cut >= 0 || !memcmp(&loaded.state(), &new_state, sizeof(State)));
    CHECK(SameOptions(loaded, saved));
    loaded.mutable_state()->gain = 55;
    loaded.SaveState();
    Settings again;
    CHECK(again.Init(false) && again.state().gain == 55);
  }
  CHECK(steps >= 8);
}

// A stuck second journal slot gets one compaction attempt. Further
// options saves defer compaction until power-up.
void TestRefusedSecondSlot() {
  test_checker.Start("TestRefusedSecondSlot");
  for (int word = 0; word < 2; ++word) {
    Setup(kCalibration, 5);
    Settings s;
    CHECK(s.Init(false));
    TestFlash().refused_word = RecordChunk(2) + 32 * word;
    s.chunk_storage_.next_record_index_ = 0xffff;  // The next save compacts.
    s.set_pitch_scale(PITCH_SCALE_MINOR);
    CHECK(s.SaveOptions());
    CHECK(s.chunk_storage_.next_record_index_ == 2);
    const uint32_t erases = TestFlashErases();
    for (int i = 0; i < 10; ++i) {
      s.set_pitch_scale(i & 1 ? PITCH_SCALE_MAJOR : PITCH_SCALE_PELOG);
      s.SaveOptions();
    }
    CHECK(TestFlashErases() <= erases + 2);
    TestFlash().refused_word = 0;
    // The first of them, saved by the compaction that found the slot again.
    Settings loaded;
    CHECK(loaded.Init(false) && !loaded.write_locked());
    CHECK(loaded.pitch_scale() == PITCH_SCALE_PELOG);
  }
}

// A brief dip at an append, even to a slot that failed before, doesn't
// defer compaction until power-up (#510).
void TestDippedRecordSlot() {
  test_checker.Start("TestDippedRecordSlot");
  for (int read = 1; read <= 8; ++read) {
    Setup(kCalibration, 5);
    Settings s;
    CHECK(s.Init(false));
    s.chunk_storage_.failed_slot_ = s.chunk_storage_.next_record_index_;
    s.set_pitch_scale(PITCH_SCALE_MINOR);
    TestFlash().pvd_reads = 0;
    TestFlash().supply_dips = 1u << (read - 1);
    s.SaveOptions();
    TestFlash().supply_dips = 0;
    CHECK(!s.chunk_storage_.compaction_failed_);
    s.set_pitch_scale(PITCH_SCALE_MAJOR);
    CHECK(s.SaveOptions());
    Settings loaded;
    CHECK(loaded.Init(false) && loaded.pitch_scale() == PITCH_SCALE_MAJOR);
    // Nor does a dip mark a slot that never failed.
    Setup(kCalibration, 5);
    Settings fresh;
    CHECK(fresh.Init(false));
    fresh.set_pitch_scale(PITCH_SCALE_MINOR);
    TestFlash().pvd_reads = 0;
    TestFlash().supply_dips = 1u << (read - 1);
    fresh.SaveOptions();
    TestFlash().supply_dips = 0;
    CHECK(fresh.chunk_storage_.failed_slot_ == 0);
  }
}

// A stuck mirror calibration word defers compaction through subsequent
// settings rollovers.
void TestStuckMirrorCalibration() {
  test_checker.Start("TestStuckMirrorCalibration");
  Setup(kCalibration, 5);
  Settings s;
  CHECK(s.Init(false));
  TestFlash().refused_word = kMirror + 64;
  Keep(kCalibration, kCalibration);
  s.chunk_storage_.next_record_index_ = 0xffff;  // The next save compacts.
  s.set_pitch_scale(PITCH_SCALE_MINOR);
  CHECK(!s.SaveOptions());
  int saves = 0;
  while (s.chunk_storage_.next_state_chunk_index_ <= kStateChunks &&
      saves < 5000) {
    s.SaveState();
    ++saves;
  }
  const uint32_t erases = TestFlashErases();
  for (int i = 0; i < 10; ++i) {
    s.mutable_state()->gain = uint8_t(i + 1);
    s.SaveState();
  }
  CHECK(TestFlashErases() == erases);
  CHECK(Release());
  TestFlash().refused_word = 0;
  Settings loaded;
  CHECK(loaded.Init(false) && !loaded.write_locked());
  CHECK(SameCalibration(loaded, kCalibration));
}

// #485: after a stock recalibration, an options save stages its record and
// rebuilds the mirror. A slot 1 that never programs erases it once, not at
// each power-up or save, and the options stay.
void TestStagedRecordRefusedSlot() {
  test_checker.Start("TestStagedRecordRefusedSlot");
  const PersistentData recalibrated = Calibration(-0.03f);
  Setup(kCalibration, 5);
  PokeChunk(kSector, PersistentData::tag, &recalibrated, sizeof(recalibrated));
  TestFlash().refused_word = RecordChunk(1);
  Settings s;
  CHECK(s.Init(false));
  s.set_pitch_scale(PITCH_SCALE_MINOR);
  const uint32_t erases = TestFlashErases();
  CHECK(s.SaveOptions());
  CHECK(TestFlashErases() == erases + 1);
  const PitchScale scales[] = { PITCH_SCALE_MINOR, PITCH_SCALE_MAJOR };
  for (int power_up = 0; power_up < 4; ++power_up) {
    const uint32_t before = TestFlashErases();
    Settings loaded;
    CHECK(loaded.Init(false) && !loaded.write_locked());
    const PitchScale scale = scales[power_up > 1];
    CHECK(loaded.pitch_scale() == scale);
    CHECK(SameCalibration(loaded, recalibrated));
    loaded.mutable_state()->gain = uint8_t(10 + power_up);
    loaded.SaveState();
    if (power_up == 1) {
      loaded.set_pitch_scale(PITCH_SCALE_MAJOR);  // Staged again.
      CHECK(loaded.SaveOptions());
    }
    if (!CHECK(TestFlashErases() == before)) {
      printf("  power-up %d: %u erases\n", power_up,
          unsigned(TestFlashErases() - before));
    }
    // Staged once per change: the old record, then each new one.
    if (!CHECK(loaded.chunk_storage_.staged_slot_ == (power_up > 0 ? 3 : 2))) {
      printf("  power-up %d: staged slot %d\n", power_up,
          loaded.chunk_storage_.staged_slot_);
    }
  }
  // Once the slot programs, the next power-up puts the record in it.
  TestFlash().refused_word = 0;
  const uint32_t before = TestFlashErases();
  Settings again;
  CHECK(again.Init(false) && again.pitch_scale() == PITCH_SCALE_MAJOR);
  CHECK(TestFlashErases() == before && !again.staging_needed());
  again.set_pitch_scale(PITCH_SCALE_PELOG);
  again.mutable_state()->gain = 77;
  again.SaveState();
  Settings last;
  CHECK(last.Init(false) && last.pitch_scale() == PITCH_SCALE_PELOG &&
      last.state().gain == 77 && MirrorHolds(recalibrated));
}

// The same state, with staging full: a changed record stays in RAM, with no
// erase. A torn slot 1 is compacted by a save, never by a power-up, and a
// second word that never programs costs no erase at power-up (#485).
void TestStagedRecordEdges() {
  test_checker.Start("TestStagedRecordEdges");
  const PersistentData recalibrated = Calibration(-0.03f);
  const int cases[] = { 1, 0, 2 };
  for (int k = 0; k < 3; ++k) {
    const int torn = cases[k];
    TestFlash().refused_word = 0;
    Setup(kCalibration, 5);
    PokeChunk(kSector, PersistentData::tag, &recalibrated,
        sizeof(recalibrated));
    TestFlash().refused_word = RecordChunk(1) + (torn == 2 ? 32 : 0);
    Settings s;
    CHECK(s.Init(false));
    s.set_pitch_scale(PITCH_SCALE_MINOR);
    CHECK(s.SaveOptions());
    if (torn == 2) {
      // Slot 1's second word never programs: torn after each attempt.
      for (int power_up = 0; power_up < 3; ++power_up) {
        const uint32_t before = TestFlashErases();
        Settings loaded;
        CHECK(loaded.Init(false) && loaded.pitch_scale() == PITCH_SCALE_MINOR);
        CHECK(TestFlashErases() == before);
      }
      continue;
    }
    if (torn) {
      TestFlash().refused_word = 0;
      const uint32_t word = 0x12345678;
      Poke(RecordChunk(1), &word, sizeof(word));
      const uint32_t before = TestFlashErases();
      Settings loaded;
      CHECK(loaded.Init(false) && loaded.pitch_scale() == PITCH_SCALE_MINOR);
      CHECK(TestFlashErases() == before && loaded.staging_needed());
      loaded.set_pitch_scale(PITCH_SCALE_MAJOR);
      CHECK(loaded.SaveOptions());
      CHECK(TestFlashErases() == before + 1 && !loaded.staging_needed());
      Settings again;
      CHECK(again.Init(false) && again.pitch_scale() == PITCH_SCALE_MAJOR);
      CHECK(TestFlashErases() == before + 1);
      continue;
    }
    Settings loaded;
    CHECK(loaded.Init(false));
    while (loaded.chunk_storage_.Stage(
        loaded.record_, loaded.chunk_storage_.staged_generation_)) {
    }
    const uint32_t before = TestFlashErases();
    loaded.set_pitch_scale(PITCH_SCALE_MAJOR);
    CHECK(!loaded.SaveOptions());
    CHECK(TestFlashErases() == before);
    Settings next;
    CHECK(next.Init(false) && TestFlashErases() == before);
    CHECK(next.pitch_scale() == PITCH_SCALE_MINOR);
  }
  TestFlash().refused_word = 0;
  // A staging slot passed over once and writable later: an edit at the same
  // generation goes past the newest, so it loads at the next power-up.
  Setup(kCalibration, 5);
  PokeChunk(kSector, PersistentData::tag, &recalibrated, sizeof(recalibrated));
  TestFlash().refused_word = RecordChunk(1);
  Settings s;
  CHECK(s.Init(false));
  s.set_pitch_scale(PITCH_SCALE_MINOR);
  TestFlashFailures() = kFlashAttempts;  // The first staging slot's word.
  CHECK(s.SaveOptions());
  CHECK(s.chunk_storage_.staged_slot_ > 2);
  Settings edited;
  CHECK(edited.Init(false) && edited.pitch_scale() == PITCH_SCALE_MINOR);
  edited.set_pitch_scale(PITCH_SCALE_MAJOR);
  CHECK(edited.SaveOptions());
  Settings loaded;
  CHECK(loaded.Init(false) && loaded.pitch_scale() == PITCH_SCALE_MAJOR);
  TestFlash().refused_word = 0;
}

int main() {
  if (!CHECK(MapBank2())) {
    return 1;
  }
  TestOptionsAppendAfterBlankGap();
  TestRecordJournal();
  TestRecordChecksum();
  TestRecordVersions();
  TestTornRecord();
  TestSector14Full();
  TestPartialOptionsErase();
  TestRefuseUnusableRewrite();
  TestInterruptedCompaction();
  TestCompactionGuards();
  TestFactoryCaliGuard();
  TestRule6ImplausibleSector15();
  TestRecoveryResetsOptions();
  TestImplausibleSaveKept();
  TestRecoveryRestoredStorage();
  TestRecordAppendRefused();
  TestRecordLowSupply();
  TestFullByteProfileDefaults();
  TestFullByteDefaultsThroughFixedProfile();
  TestEarlierFullByteOptions();
  TestGesturePersistence();
  TestStockAssignmentReturns();
  TestRefusedTargetRecord();
  TestRefusedFeedbackRecord();
  TestEarlierFirmware();
  TestNoForeignTagInSector15();
  TestStockForeignInSector15();
  TestRecordsInMirrorSector();
  TestStuckRecordSlot();
  TestStuckSlotRollover();
  TestStuckCopySlot();
  TestRefusedSecondSlot();
  TestDippedRecordSlot();
  TestStuckMirrorCalibration();
  TestStagedRecordRefusedSlot();
  TestStagedRecordEdges();
  test_checker.Start("main");
  CHECK(TestFlash().violations == 0);
  CHECK(TestFlash().wide_sectors == 0);
  return test_checker.failures() ? 1 : 0;
}
