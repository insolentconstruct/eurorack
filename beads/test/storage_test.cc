// Copyright 2026 Insolent Construct.
//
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
// Settings storage tests: every flash operation is checked, records are only
// programmed onto erased flash, and the boot guard (the masked reader,
// damaged settings, the calibration mirror, the write lock, the repair made
// by holding SEED at power-up and the low-supply check).

#include <cmath>
#include <cstdio>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>

#include "beads/test/test_checker.h"

#define private public
#include "beads/settings.h"
#include "beads/calibrator.h"
#undef private

bool test_down[4];
uint32_t test_writes;

using namespace beads;

const uint32_t kSector = 0x081e0000;
const uint32_t kMirror = 0x081c0000;
const uint32_t kSectorSize = 0x20000;
const uint32_t kCalibrationChunk = (8 + sizeof(PersistentData) + 31) & ~31u;
const uint32_t kStateChunk = (8 + sizeof(State) + 31) & ~31u;
const int kStateChunks = (kSectorSize - kCalibrationChunk) / kStateChunk;

uint32_t StateChunk(int index) {
  return kSector + kCalibrationChunk + kStateChunk * (index - 1);
}

uint32_t MirrorStateChunk(int index) {
  return kMirror + kCalibrationChunk + kStateChunk * (index - 1);
}

int FreeMirrorSlot(Settings* s) {
  State unused;
  uint16_t slot;
  s->chunk_storage_.ReadMirrorState(&unused, &slot);
  return slot;
}

// Plain copies of bank 2, made with the damaged pages readable.
void Peek(void* destination, uint32_t address, size_t size) {
  TestFlashExpose(true);
  memcpy(destination, reinterpret_cast<const void*>(address), size);
  TestFlashExpose(false);
}

void Poke(uint32_t address, const void* source, size_t size) {
  TestFlashExpose(true);
  memcpy(reinterpret_cast<void*>(address), source, size);
  TestFlashExpose(false);
}

void Wipe() {
  TestFlashRepairAll();
  memset(reinterpret_cast<void*>(0x08100000), 255, 0x100000);
  TestFlashBudget() = -1;
  TestFlashFailures() = 0;
  TestFlashStuckErases() = 0;
  TestFlashErrors() = 0;
}

struct Snapshot {
  uint8_t sector[kSectorSize];
  uint8_t mirror[kSectorSize];
  uint32_t writes;
  uint32_t erases;
};

void Take(Snapshot* s) {
  Peek(s->sector, kSector, kSectorSize);
  Peek(s->mirror, kMirror, kSectorSize);
  s->writes = test_writes;
  s->erases = TestFlashErases();
}

// Nothing erased or programmed since the snapshot.
bool Unchanged(const Snapshot& s) {
  static uint8_t now[kSectorSize];
  bool same = test_writes == s.writes && TestFlashErases() == s.erases;
  Peek(now, kSector, kSectorSize);
  same = same && !memcmp(now, s.sector, kSectorSize);
  Peek(now, kMirror, kSectorSize);
  return same && !memcmp(now, s.mirror, kSectorSize);
}

static Snapshot snapshot;

// As Settings::Init sets them.
PersistentData Factory() {
  PersistentData data;
  memset(&data, 0, sizeof(data));
  for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
    const bool cv = i == CV_ADC_CHANNEL_ASSIGN || i == CV_ADC_CHANNEL_DENSITY;
    const bool pitch = i == CV_ADC_CHANNEL_PITCH;
    data.adc_calibration[i].scale = pitch ? -120.0f : (cv ? -2.0f : -3.2f);
    data.adc_calibration[i].offset = pitch ? 60.0f : (cv ? 1.0f : 1.6f);
  }
  return data;
}

// A calibration of the module's own, within 25% of the factory values.
PersistentData Calibration(float detune) {
  PersistentData data = Factory();
  for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
    data.adc_calibration[i].scale *= 1.0f + detune + 0.01f * i;
    data.adc_calibration[i].offset *= 1.0f - detune;
  }
  return data;
}

State Defaults() {
  Settings s;
  Wipe();
  s.Init(false);
  return s.state();
}

bool SameCalibration(const Settings& s, const PersistentData& data) {
  return !memcmp(s.persistent_data().adc_calibration, data.adc_calibration,
      sizeof(data.adc_calibration));
}

bool SameState(const Settings& s, const State& state) {
  return !memcmp(&s.state(), &state, sizeof(State));
}

// A module in use: its calibration, then a few saves. Returns the last
// state; the terminator is chunk saves + 2.
// Written as stock writes it: a calibration out of range is saved too.
State Setup(const PersistentData& calibration, int saves) {
  Wipe();
  Settings s;
  s.Init(false);
  s.chunk_storage_.set_calibration_check(NULL, NULL);
  memcpy(s.mutable_persistent_data()->adc_calibration,
      calibration.adc_calibration, sizeof(calibration.adc_calibration));
  s.SavePersistentData();
  for (int i = 0; i < saves; ++i) {
    s.mutable_state()->media = i & 3;
    s.mutable_state()->gain = uint8_t(i + 1);
    s.mutable_state()->monophonic_mode = 1;
    s.SaveState();
  }
  return s.state();
}

// The sector as stock firmware loads it.
bool StockLoads(const PersistentData& calibration, const State& state) {
  PersistentData data;
  State loaded;
  memset(&data, 0, sizeof(data));
  memset(&loaded, 0, sizeof(loaded));
  stmlib::ChunkStorage<15, PersistentData, State> stock;
  return stock.Init(&data, &loaded) && \
      !memcmp(data.adc_calibration, calibration.adc_calibration,
          sizeof(calibration.adc_calibration)) && \
      !memcmp(&loaded, &state, sizeof(State));
}

bool MirrorHolds(const PersistentData& calibration) {
  uint8_t chunk[kCalibrationChunk];
  Peek(chunk, kMirror, sizeof(chunk));
  const PersistentData* data = reinterpret_cast<const PersistentData*>(
      chunk + 8);
  return !memcmp(data->adc_calibration, calibration.adc_calibration,
      sizeof(calibration.adc_calibration));
}

void TestMaskedReader() {
  test_checker.Start("TestMaskedReader");
  Wipe();
  const uint32_t base = 0x08100000 + 0x1000;
  uint8_t pattern[256];
  for (int i = 0; i < 256; ++i) {
    pattern[i] = uint8_t(i * 7 + 3);
  }
  Poke(base, pattern, sizeof(pattern));
  uint32_t words[64];
  const int masked = TestFlash().masked_reads;
  CHECK(Flash::Read(base, words, sizeof(words)));
  CHECK(!memcmp(words, pattern, sizeof(words)));
  CHECK(TestFlash().masked_reads == masked + 1);
  // The previous masks come back, whatever they were.
  CHECK(TestFlash().faultmask == 0);
  CHECK(TestFlash().scb.CCR == 0);
  TestFlash().scb.CCR = 0x200;
  CHECK(Flash::Read(base, words, 32));
  CHECK(TestFlash().scb.CCR == 0x200);
  TestFlash().scb.CCR = 0x200 | SCB_CCR_BFHFNMIGN_Msk;
  TestFlash().faultmask = 1;
  CHECK(Flash::Read(base, words, 32));
  CHECK(TestFlash().faultmask == 1);
  CHECK(TestFlash().scb.CCR == (0x200 | SCB_CCR_BFHFNMIGN_Msk));
  TestFlash().faultmask = 0;
  TestFlash().scb.CCR = 0;
  // A flag left by an earlier read doesn't fail a clean one.
  TestFlashErrors() = FLASH_SR_DBECCERR;
  CHECK(Flash::Read(base, words, 32));

  TestFlashDamage(base + 64);
  TestFlash().scb.CFSR.value = 1;  // An unrelated status bit stays.
  CHECK(!Flash::Read(base, words, 128));
  CHECK(!TestFlash().stale);  // The undefined words aren't left cached.
  CHECK(TestFlash().scb.CFSR.value == 1);  // Nor the bus fault status,
  CHECK(TestFlash().stale_fault_status == 0);  // cleared before unmasking.
  TestFlash().scb.CFSR.value = 0;
  CHECK(TestFlashErrors() == 0);
  CHECK(TestFlash().faultmask == 0 && TestFlash().scb.CCR == 0);
  // Neighbouring words read clean, across a word boundary too.
  CHECK(Flash::Read(base + 32, words, 32));
  CHECK(!memcmp(words, pattern + 32, 32));
  CHECK(Flash::Read(base + 96, words, 32));
  CHECK(!Flash::Read(base + 60, words, 8));
  CHECK(!Flash::Read(base + 92, words, 8));
  // Several damaged words in one read; reads after a failed one.
  TestFlashDamage(base + 160);
  CHECK(!Flash::Read(base, words, 256));
  CHECK(Flash::Read(base, words, 64));
  CHECK(!memcmp(words, pattern, 64));
  TestFlashDamage(0x08103000);
  CHECK(!Flash::IsBlank(0x08102000, 0x2000));
  CHECK(!Flash::IsReadable(0x08100000, 0x2000));
  CHECK(Flash::IsReadable(0x08100000, 0x1000));
  CHECK(Flash::IsBlank(0x08100000, 0x1000));
  CHECK(TestFlash().violations == 0);
}

// Reads copy bytes, so the destination may be any record at any address.
void TestReadIntoRecords() {
  test_checker.Start("TestReadIntoRecords");
  Wipe();
  const uint32_t base = 0x08100000 + 0x1000;
  const PersistentData calibration = Calibration(0.1f);
  Poke(base, &calibration, sizeof(calibration));
  PersistentData data;
  CHECK(Flash::Read(base, &data, sizeof(data)));
  CHECK(!memcmp(&data, &calibration, sizeof(data)));
  uint8_t bytes[sizeof(calibration) + 1];
  bytes[0] = 0x5a;
  CHECK(Flash::Read(base, &bytes[1], sizeof(calibration)));
  CHECK(bytes[0] == 0x5a);
  CHECK(!memcmp(&bytes[1], &calibration, sizeof(calibration)));
  CHECK(TestFlash().violations == 0);
}

// Both copies of the calibration lost, as only damage can leave them.
void LoseCalibration(int damage) {
  if (damage == 0) {
    TestFlashDamage(kSector + 64);
    TestFlashDamage(kMirror + 32);
  } else {
    uint8_t byte = 0x12;
    Poke(kSector + 40, &byte, 1);
    Poke(kMirror + 40, &byte, 1);
  }
}

void TestCalibrationFromMirror() {
  test_checker.Start("TestCalibrationFromMirror");
  const State defaults = Defaults();
  const PersistentData calibration = Calibration(0.1f);
  // An uncorrectable error at every word of the calibration, or a clean one
  // failing its checks: restored from the mirror byte for byte, with the
  // states that loaded, and no lock.
  for (int damage = 0; damage < 7; ++damage) {
    const State saved = Setup(calibration, 5);
    uint8_t mirror[kCalibrationChunk];
    Peek(mirror, kMirror, sizeof(mirror));
    if (damage < 4) {
      TestFlashDamage(kSector + 32 * damage);
    } else {
      uint8_t header[8];
      Peek(header, kSector, sizeof(header));
      header[damage == 4 ? 0 : (damage == 5 ? 4 : 6)] ^= 1;
      Poke(kSector, header, sizeof(header));
    }
    Settings s;
    CHECK(s.Init(false));  // No factory test.
    CHECK(!s.write_locked());
    CHECK(s.repair() == STORAGE_REPAIR_NONE);
    CHECK(SameState(s, saved));
    CHECK(SameCalibration(s, calibration));
    CHECK(TestFlash().num_damaged == 0);
    uint8_t stored[kCalibrationChunk];
    Peek(stored, kSector, sizeof(stored));
    CHECK(!memcmp(stored, mirror, sizeof(stored)));
    CHECK(StockLoads(calibration, saved));
  }
  // SEED held as well: the state resets, as stock.
  {
    Setup(calibration, 5);
    TestFlashDamage(kSector);
    Settings s;
    CHECK(s.Init(true));
    CHECK(s.repair() == STORAGE_REPAIR_NONE);
    CHECK(SameState(s, defaults));
    CHECK(SameCalibration(s, calibration));
  }
  // An intact calibration out of range, and a mirror that isn't: the
  // mirror's.
  {
    PersistentData wild = calibration;
    wild.adc_calibration[CV_ADC_CHANNEL_PITCH].scale *= 1.5f;
    Setup(wild, 1);
    uint8_t chunk[kCalibrationChunk];
    Peek(chunk, kSector, sizeof(chunk));
    const State saved = Setup(calibration, 5);
    Poke(kSector, chunk, sizeof(chunk));
    Settings s;
    CHECK(s.Init(false) && !s.write_locked());
    CHECK(SameCalibration(s, calibration));
    CHECK(SameState(s, saved));
    CHECK(StockLoads(calibration, saved));
  }
}

// No valid state, an intact calibration out of range and a good mirror:
// the mirror's calibration is chosen before anything is written.
void TestRestoredCalibrationChoice() {
  test_checker.Start("TestRestoredCalibrationChoice");
  const State defaults = Defaults();
  const PersistentData calibration = Calibration(0.1f);
  PersistentData wild = calibration;
  wild.adc_calibration[CV_ADC_CHANNEL_PITCH].scale *= 1.5f;
  for (int unreadable = 0; unreadable < 2; ++unreadable) {
    Setup(wild, 1);
    uint8_t chunk[kCalibrationChunk];
    Peek(chunk, kSector, sizeof(chunk));
    Setup(calibration, 5);
    Poke(kSector, chunk, sizeof(chunk));
    if (unreadable) {
      TestFlashDamage(StateChunk(1));
    } else {
      uint8_t byte = 0;
      Poke(StateChunk(1) + 12, &byte, 1);
    }
    static uint8_t mirror[kSectorSize];
    Peek(mirror, kMirror, kSectorSize);
    Settings s;
    CHECK(s.Init(false) && !s.write_locked());
    CHECK(SameCalibration(s, calibration));
    CHECK(SameState(s, defaults));
    static uint8_t now[kSectorSize];
    Peek(now, kMirror, kSectorSize);
    CHECK(!memcmp(now, mirror, kCalibrationChunk));
    Peek(chunk, kSector, sizeof(chunk));
    CHECK(!memcmp(chunk, mirror, sizeof(chunk)));
    CHECK(StockLoads(calibration, defaults));
  }
}

// Stock rewrites a blank or invalid calibration with the factory values; a
// module's own is never exactly those, so the mirror's comes back.
void TestFactoryCalibrationGuard() {
  test_checker.Start("TestFactoryCalibrationGuard");
  const State defaults = Defaults();
  const PersistentData calibration = Calibration(0.1f);
  uint8_t factory[kCalibrationChunk];  // Defaults() leaves a new sector.
  Peek(factory, kSector, sizeof(factory));
  // With states after it, and with none (the stock rewrite cut short).
  for (int states = 0; states < 2; ++states) {
    const State saved = Setup(calibration, 5);
    Poke(kSector, factory, sizeof(factory));
    if (!states) {
      static uint8_t blank[kSectorSize];
      memset(blank, 255, sizeof(blank));
      Poke(StateChunk(1), blank, kSectorSize - kCalibrationChunk);
    }
    static uint8_t mirror[kSectorSize];
    Peek(mirror, kMirror, kSectorSize);
    Settings s;
    CHECK(s.Init(false) && !s.write_locked());
    CHECK(SameCalibration(s, calibration));
    CHECK(SameState(s, states ? saved : defaults));
    static uint8_t now[kSectorSize];
    Peek(now, kMirror, kSectorSize);
    CHECK(!memcmp(now, mirror, kCalibrationChunk));
    CHECK(StockLoads(calibration, states ? saved : defaults));
  }
  // Factory values in both, as on a new or repaired module, or with no
  // mirror: kept, and nothing written at each boot.
  for (int mirror = 0; mirror < 2; ++mirror) {
    Wipe();
    Settings fresh;
    fresh.Init(false);
    if (mirror) {
      static uint8_t blank[kSectorSize];
      memset(blank, 255, sizeof(blank));
      Poke(kMirror, blank, kSectorSize);
    }
    Take(&snapshot);
    Settings again;
    CHECK(again.Init(false) && !again.write_locked());
    CHECK(SameCalibration(again, Factory()));
    CHECK(Unchanged(snapshot));
  }
}

void TestCalibrationLost() {
  test_checker.Start("TestCalibrationLost");
  const State defaults = Defaults();
  const PersistentData calibration = Calibration(0.1f);
  // The calibration unreadable or invalid, and the mirror unreadable,
  // invalid, out of range or blank: the guarded state.
  for (int mirror = 0; mirror < 4; ++mirror) {
    for (int damage = 0; damage < 2; ++damage) {
      PersistentData wild = calibration;
      wild.adc_calibration[CV_ADC_CHANNEL_SHAPE].scale *= 1.5f;
      Setup(mirror == 2 ? wild : calibration, 5);
      if (damage == 0) {
        TestFlashDamage(kSector + 96);
      } else {
        uint8_t byte = 0x12;
        Poke(kSector + 40, &byte, 1);
      }
      if (mirror == 0) {
        TestFlashDamage(kMirror + 64);
      } else if (mirror == 1) {
        uint8_t byte = 0x12;
        Poke(kMirror + 20, &byte, 1);
      } else if (mirror == 3) {
        static uint8_t blank[kSectorSize];
        memset(blank, 255, sizeof(blank));
        Poke(kMirror, blank, kSectorSize);
      }
      Take(&snapshot);
      Settings s;
      CHECK(s.Init(false));  // No factory test.
      CHECK(s.write_locked());
      CHECK(s.repair() == STORAGE_REPAIR_NONE);
      CHECK(SameState(s, defaults));
      CHECK(SameCalibration(s, Factory()));
      CHECK(Unchanged(snapshot));
    }
  }
}

void TestImplausibleCalibrationWithoutMirror() {
  test_checker.Start("TestImplausibleCalibrationWithoutMirror");
  const State defaults = Defaults();
  for (int nan = 0; nan < 2; ++nan) {
    PersistentData wild = Factory();
    wild.adc_calibration[CV_ADC_CHANNEL_PITCH].offset =
        nan ? __builtin_nanf("") : 84.0f;
    for (int mirror = 0; mirror < 2; ++mirror) {
      Setup(wild, 5);
      if (!mirror) {
        static uint8_t blank[kSectorSize];
        memset(blank, 255, sizeof(blank));
        Poke(kMirror, blank, sizeof(blank));
      }
      Take(&snapshot);
      Settings s;
      CHECK(s.Init(false) && s.write_locked());
      CHECK(SameState(s, defaults));
      CHECK(SameCalibration(s, Factory()));
      s.SaveState();
      CHECK(Unchanged(snapshot));

      Settings repair;
      CHECK(repair.Init(true) && !repair.write_locked());
      CHECK(repair.repair() == STORAGE_REPAIR_CALIBRATION_RESET);
      CHECK(StockLoads(Factory(), defaults));
    }
  }
}

void TestFactoryPrimaryInterruptedRecalibration() {
  test_checker.Start("TestFactoryPrimaryInterruptedRecalibration");
  const State defaults = Defaults();
  uint8_t factory[kCalibrationChunk];
  Peek(factory, kSector, sizeof(factory));
  const PersistentData old_calibration = Calibration(0.1f);
  const PersistentData new_calibration = Calibration(-0.1f);
  for (int cut = 0; cut <= 17; ++cut) {
    Setup(old_calibration, 5);
    Poke(kSector, factory, sizeof(factory));
    TestFlashBudget() = 0;
    Settings s;
    CHECK(s.Init(false));
    CHECK(SameCalibration(s, old_calibration));
    *s.mutable_persistent_data() = new_calibration;
    TestFlashBudget() = cut;
    s.SavePersistentData();
    TestFlashBudget() = -1;

    Settings loaded;
    if (cut >= 1 && cut <= 4) {
      // Stock can rebuild the primary here, with factory values.
      PersistentData stock_calibration = Factory();
      State stock_state = defaults;
      const int wide = TestFlash().wide_sectors;
      stmlib::ChunkStorage<15, PersistentData, State> stock;
      CHECK(!stock.Init(&stock_calibration, &stock_state));
      TestFlash().wide_sectors = wide;  // stmlib names the sector 15.
      CHECK(stock_calibration.SameCalibration(Factory()));
      CHECK(MirrorHolds(old_calibration));
    }
    CHECK(loaded.Init(false) && !loaded.write_locked());
    CHECK(SameCalibration(
        loaded, cut <= 11 ? old_calibration : new_calibration));
  }
}

void TestAppendAfterBlankGap() {
  test_checker.Start("TestAppendAfterBlankGap");
  const PersistentData calibration = Calibration(0.1f);
  Setup(calibration, 3);
  uint8_t blank[kStateChunk];
  memset(blank, 255, sizeof(blank));
  Poke(StateChunk(3), blank, sizeof(blank));

  Settings s;
  CHECK(s.Init(false) && !s.write_locked());
  CHECK(s.state().gain == 1);
  s.mutable_state()->gain = 99;
  s.SaveState();
  CHECK(StockLoads(calibration, s.state()));
}

void TestAppendBeforeUnreadableState() {
  test_checker.Start("TestAppendBeforeUnreadableState");
  const PersistentData calibration = Calibration(0.1f);
  Setup(calibration, 2);
  uint8_t blank[kStateChunk];
  memset(blank, 255, sizeof(blank));
  Poke(StateChunk(2), blank, sizeof(blank));
  TestFlashDamage(StateChunk(3));

  Settings s;
  CHECK(s.Init(false) && !s.write_locked());
  s.mutable_state()->gain = 99;
  CHECK(s.SaveState());
  CHECK(TestFlash().num_damaged == 0);
  if (!TestFlash().num_damaged) {
    CHECK(StockLoads(calibration, s.state()));
  }
}

void TestStateTerminator() {
  test_checker.Start("TestStateTerminator");
  const State defaults = Defaults();
  const PersistentData calibration = Calibration(-0.1f);
  // An unreadable record ends the states, as a torn one does: what an
  // interrupted append leaves. After none, one or many valid records.
  const int saves[] = { 0, 0, 10, 10 };
  const int damaged[] = { 1, 2, 12, 6 };
  for (int i = 0; i < 4; ++i) {
    Setup(calibration, saves[i]);
    State last;
    Peek(&last, StateChunk(damaged[i] - 1) + 8, sizeof(last));
    TestFlashDamage(StateChunk(damaged[i]));
    Settings s;
    CHECK(s.Init(false));
    CHECK(!s.write_locked());
    CHECK(SameCalibration(s, calibration));
    CHECK(SameState(s, damaged[i] == 1 ? defaults : last));
    // Boot rewrote the sector (#482): the next save appends.
    CHECK(TestFlash().num_damaged == 0);
    const uint32_t erases = TestFlashErases();
    s.mutable_state()->gain = 99;
    s.SaveState();
    CHECK(TestFlashErases() == erases);
    CHECK(s.chunk_storage_.next_state_chunk_index_ == 3);
    Settings loaded;
    CHECK(loaded.Init(false) && !loaded.write_locked());
    CHECK(SameState(loaded, s.state()));
    CHECK(StockLoads(calibration, s.state()));
  }
  // Past the terminator nothing is read at boot.
  const int unread[] = { 13, 14, 40, kStateChunks };
  for (size_t i = 0; i < sizeof(unread) / sizeof(unread[0]); ++i) {
    const State saved = Setup(calibration, 10);
    TestFlashDamage(StateChunk(unread[i]));
    Take(&snapshot);
    Settings s;
    CHECK(s.Init(false));
    CHECK(!s.write_locked());
    CHECK(SameState(s, saved));
    CHECK(SameCalibration(s, calibration));
    CHECK(Unchanged(snapshot));
    // Rewrite before the next save would expose the damaged word to stock.
    for (int j = 0; j < unread[i] - 12; ++j) {
      s.mutable_state()->gain = uint8_t(100 + j);
      s.SaveState();
    }
    CHECK(TestFlash().num_damaged == 0);
    CHECK(s.chunk_storage_.next_state_chunk_index_ == 2);
    Settings loaded;
    CHECK(loaded.Init(false) && !loaded.write_locked());
    CHECK(SameState(loaded, s.state()));
  }
}

// #482: States that end at an unreadable word, as a cut append leaves them,
// are rewritten at power-up: stock reads that word and faults. Not on a low
// supply, and a cut during that rewrite keeps the State.
void TestUnreadableTerminatorRewritten() {
  test_checker.Start("TestUnreadableTerminatorRewritten");
  const PersistentData calibration = Calibration(-0.1f);
  const int damaged[] = { 2, 6, 12 };
  for (int i = 0; i < 3; ++i) {
    Setup(calibration, 10);
    State last;
    Peek(&last, StateChunk(damaged[i] - 1) + 8, sizeof(last));
    TestFlashDamage(StateChunk(damaged[i]));
    // A low supply defers it to a later power-up.
    Take(&snapshot);
    TestFlash().supply_low = true;
    Settings low;
    CHECK(low.Init(false) && !low.write_locked());
    TestFlash().supply_low = false;
    CHECK(Unchanged(snapshot) && TestFlash().num_damaged == 1);
    const uint32_t erases = TestFlashErases();
    Settings s;
    CHECK(s.Init(false) && !s.write_locked());
    CHECK(TestFlashErases() == erases + 1);
    CHECK(TestFlash().num_damaged == 0);
    CHECK(SameState(s, last) && SameCalibration(s, calibration));
    CHECK(StockLoads(calibration, s.state()));
    // Once rewritten, power-ups write nothing.
    Take(&snapshot);
    Settings again;
    CHECK(again.Init(false) && SameState(again, last));
    CHECK(Unchanged(snapshot));
  }
  // A cut at any step of the boot rewrite: the next power-up finishes it.
  int steps = -1;
  for (int cut = -1; cut <= steps; ++cut) {
    Setup(calibration, 10);
    State last;
    Peek(&last, StateChunk(6) + 8, sizeof(last));
    TestFlashDamage(StateChunk(7));
    const uint32_t operations = test_writes + TestFlashErases();
    TestFlashBudget() = cut;
    Settings s;
    s.Init(false);
    TestFlashBudget() = -1;
    if (cut < 0) {
      steps = int(test_writes + TestFlashErases() - operations);
    }
    Settings loaded;
    CHECK(loaded.Init(false) && !loaded.write_locked());
    if (!CHECK(SameState(loaded, last) &&
        SameCalibration(loaded, calibration) &&
        TestFlash().num_damaged == 0 &&
        StockLoads(calibration, loaded.state()))) {
      printf("  cut %d of %d\n", cut, steps);
    }
  }
  CHECK(steps >= 3);
  // With no room for a copy in the mirror, boot leaves the readable States
  // to the next save rather than erase them unprotected.
  for (int cut = 0; cut < 2; ++cut) {
    Setup(calibration, 10);
    State last;
    Peek(&last, StateChunk(6) + 8, sizeof(last));
    TestFlashDamage(StateChunk(7));
    static uint8_t used[kSectorSize];
    memset(used, 0, sizeof(used));
    Poke(MirrorStateChunk(1), used, kSectorSize - kCalibrationChunk);
    Take(&snapshot);
    TestFlashBudget() = cut ? 1 : -1;
    Settings s;
    CHECK(s.Init(false) && SameState(s, last));
    TestFlashBudget() = -1;
    CHECK(Unchanged(snapshot));
    Settings loaded;
    CHECK(loaded.Init(false) && SameState(loaded, last));
  }
}


// #453: a cut at any step of a full sector's rewrite keeps the old or the
// new State, never the defaults: the mirror takes a copy first. Also with
// the mirror's next slot unreadable, as a cut copy leaves it. With no room
// left in the mirror there is no copy, and a cut loses the State as stock.
void TestRolloverKeepsState() {
  test_checker.Start("TestRolloverKeepsState");
  const State defaults = Defaults();
  const PersistentData calibration = Calibration(0.07f);
  for (int mirror = 0; mirror < 3; ++mirror) {
    int steps = -1;
    for (int cut = -1; cut <= steps; ++cut) {
      const State old_state = Setup(calibration, kStateChunks - 1);
      Settings s;
      CHECK(s.Init(false) && !s.write_locked());
      CHECK(s.chunk_storage_.next_state_chunk_index_ == kStateChunks + 1);
      if (mirror == 1) {
        TestFlashDamage(MirrorStateChunk(FreeMirrorSlot(&s)));
      } else if (mirror == 2) {
        static uint8_t used[kSectorSize];
        memset(used, 0, sizeof(used));
        Poke(MirrorStateChunk(1), used, kSectorSize - kCalibrationChunk);
      }
      s.mutable_state()->gain = 201;
      s.mutable_state()->frozen = 1;
      const State new_state = s.state();
      const uint32_t operations = test_writes + TestFlashErases();
      TestFlashBudget() = cut;
      s.SaveState();
      TestFlashBudget() = -1;
      if (cut < 0) {
        steps = int(test_writes + TestFlashErases() - operations);
      }
      Settings loaded;
      CHECK(loaded.Init(false) && !loaded.write_locked());
      CHECK(SameCalibration(loaded, calibration));
      // The sector is erased at the second step, or the first with no copy.
      const int erase_step = mirror == 2 ? 0 : 1;
      const State& expected = cut >= 0 && cut <= erase_step ? old_state
          : cut < 0 || cut >= 6 || mirror < 2 ? new_state : defaults;
      if (!CHECK(SameState(loaded, expected))) {
        printf("  mirror %d, cut %d of %d\n", mirror, cut, steps);
      }
      Settings again;
      CHECK(again.Init(false) && SameState(again, loaded.state()));
      CHECK(StockLoads(calibration, again.state()));
    }
    // The copy, the erase, four calibration words, the State and the word
    // that retires the copy.
    CHECK(steps == (mirror == 2 ? 6 : 8));
  }
}

// Refuses the erase that follows the next write.
void RefuseErase() {
  TestFlashFailures() = kFlashAttempts;
  TestFlash().on_write = NULL;
}

// A stock rewrite cut short after this firmware's last rollover: the copy
// was retired, or never made with one slot left, so it is not used and the
// State resets as before #453. After a stock recalibration, not even a copy
// a failed erase left unretired is used. A refused retiring word is written
// at the next power-up. With two slots left there is no copy, which a torn
// retiring word in the last slot would leave live.
void TestStaleMirrorCopy() {
  test_checker.Start("TestStaleMirrorCopy");
  const State defaults = Defaults();
  const PersistentData calibration = Calibration(0.07f);
  // Stock's erase, its four calibration words, or a new calibration.
  const int budgets[] = { 1, 5, 5 };
  for (int i = 0; i < 7; ++i) {
    Setup(calibration, kStateChunks - 1);
    if (i == 3 || i == 6) {
      static uint8_t used[kSectorSize];
      memset(used, 0, sizeof(used));
      Poke(MirrorStateChunk(1), used,
          kSectorSize - kCalibrationChunk - (i == 3 ? 1 : 2) * kStateChunk);
    }
    Settings s;
    CHECK(s.Init(false));
    s.mutable_state()->gain = 201;
    TestFlash().on_write = i == 4 ? &RefuseErase : NULL;
    // The copy, the erase, four calibration words and the State.
    TestFlashBudget() = i >= 5 ? 7 : -1;
    s.SaveState();
    TestFlashBudget() = -1;
    CHECK(s.chunk_storage_.next_state_chunk_index_ == (i == 4 ? 0xffff : 2));
    if (i == 6) {
      TestFlashDamage(MirrorStateChunk(kStateChunks));
    }
    if (i >= 5) {
      Settings boot;
      CHECK(boot.Init(false) && SameState(boot, s.state()));
    }
    PersistentData data;
    State state;
    const int wide = TestFlash().wide_sectors;
    stmlib::ChunkStorage<15, PersistentData, State> stock;
    CHECK(stock.Init(&data, &state));
    state.gain = 202;
    stock.SaveState();
    if (i == 2 || i == 4) {
      data = Calibration(-0.07f);
    }
    TestFlashBudget() = budgets[i == 4 ? 2 : i % 3];
    stock.SavePersistentData();
    TestFlashBudget() = -1;
    TestFlash().wide_sectors = wide;  // stmlib names the sector 15.
    Settings loaded;
    CHECK(loaded.Init(false) && !loaded.write_locked());
    CHECK(SameCalibration(loaded,
        i == 2 || i == 4 ? Calibration(-0.07f) : calibration));
    if (!CHECK(SameState(loaded, defaults))) {
      printf("  case %d\n", i);
    }
  }
}

// The boot after a cut restores the State from the mirror and rewrites the
// sector. A torn copy in that rewrite doesn't hide the State, and with no
// room for a new copy the old one is still retired, in the last slot past a
// torn one.
void TestMirrorRecovery() {
  test_checker.Start("TestMirrorRecovery");
  const State defaults = Defaults();
  const PersistentData calibration = Calibration(0.07f);
  // A torn copy unreadable, or readable with a bad checksum; then no room.
  for (int c = 0; c < 3; ++c) {
    const bool room = c == 2;
    Setup(calibration, kStateChunks - 1);
    Settings s;
    CHECK(s.Init(false));
    if (room) {
      // Three free slots: the copy and two to retire it.
      static uint8_t used[kSectorSize];
      memset(used, 0, sizeof(used));
      Poke(MirrorStateChunk(1), used,
          kSectorSize - kCalibrationChunk - 3 * kStateChunk);
    }
    s.mutable_state()->gain = 201;
    const State saved = s.state();
    TestFlashBudget() = 2;  // The copy and the erase.
    s.SaveState();
    TestFlashBudget() = -1;
    if (!room) {
      // The boot's rewrite tears its copy before erasing.
      Settings torn;
      const int slot = FreeMirrorSlot(&torn);
      TestFlashBudget() = 0;
      CHECK(torn.Init(false) && SameState(torn, saved));
      TestFlashBudget() = -1;
      if (c == 0) {
        TestFlashDamage(MirrorStateChunk(slot));
      } else {
        uint8_t chunk[kStateChunk];
        Peek(chunk, MirrorStateChunk(slot - 1), sizeof(chunk));
        chunk[12] ^= 0x5a;
        Poke(MirrorStateChunk(slot), chunk, sizeof(chunk));
      }
      Settings loaded;
      CHECK(loaded.Init(false) && SameState(loaded, saved));
      CHECK(StockLoads(calibration, saved));
    } else {
      TestFlashDamage(MirrorStateChunk(kStateChunks - 1));
      Settings loaded;
      CHECK(loaded.Init(false) && SameState(loaded, saved));
      // A stock rewrite cut short later can't bring that copy back.
      PersistentData data;
      State state;
      const int wide = TestFlash().wide_sectors;
      stmlib::ChunkStorage<15, PersistentData, State> stock;
      CHECK(stock.Init(&data, &state));
      state.gain = 202;
      stock.SaveState();
      TestFlashBudget() = 1;
      stock.SavePersistentData();
      TestFlashBudget() = -1;
      TestFlash().wide_sectors = wide;  // stmlib names the sector 15.
      Settings after;
      CHECK(after.Init(false) && SameState(after, defaults));
    }
  }
}

void TestInterruptedAppend() {
  test_checker.Start("TestInterruptedAppend");
  const PersistentData calibration = Calibration(0.05f);
  // Power lost before the program: the previous state loads.
  {
    const State saved = Setup(calibration, 4);
    Settings s;
    CHECK(s.Init(false));
    s.mutable_state()->gain = 77;
    TestFlashBudget() = 0;
    s.SaveState();
    TestFlashBudget() = -1;
    Settings loaded;
    CHECK(loaded.Init(false) && !loaded.write_locked());
    CHECK(SameState(loaded, saved));
  }
  // A torn record, clean but failing its checksum, after valid ones: loads
  // as stock does, and the next save starts the sector over.
  const State saved = Setup(calibration, 4);
  uint8_t torn[32];
  Peek(torn, StateChunk(5), sizeof(torn));
  torn[12] = 0x00;
  Poke(StateChunk(6), torn, sizeof(torn));
  Settings s;
  CHECK(s.Init(false));
  CHECK(!s.write_locked());
  CHECK(SameState(s, saved));
  const uint32_t erases = TestFlashErases();
  s.mutable_state()->gain = 78;
  s.SaveState();
  CHECK(TestFlashErases() == erases + 1);
  CHECK(s.chunk_storage_.next_state_chunk_index_ == 2);
  Settings loaded;
  CHECK(loaded.Init(false) && SameState(loaded, s.state()));
  CHECK(StockLoads(calibration, s.state()));
}

void TestInterruptedRewrite() {
  test_checker.Start("TestInterruptedRewrite");
  const PersistentData old_calibration = Calibration(0.1f);
  const PersistentData new_calibration = Calibration(-0.1f);
  // A calibration save: mirror erase, four mirror words, the State's copy
  // (#453), sector erase, four calibration words, the state.
  for (int cut = 0; cut <= 12; ++cut) {
    const State saved = Setup(old_calibration, 6);
    Settings s;
    CHECK(s.Init(false));
    memcpy(s.mutable_persistent_data()->adc_calibration,
        new_calibration.adc_calibration,
        sizeof(new_calibration.adc_calibration));
    TestFlashBudget() = cut;
    s.SavePersistentData();
    TestFlashBudget() = -1;

    Settings loaded;
    CHECK(loaded.Init(false));  // Never the factory test.
    CHECK(!loaded.write_locked());
    // Erased, the calibration and State come back from the mirror.
    CHECK(SameState(loaded, saved));
    CHECK(SameCalibration(
        loaded, cut <= 6 ? old_calibration : new_calibration));
    // Whatever came back is stable.
    Settings again;
    CHECK(again.Init(false) && !again.write_locked());
    CHECK(SameState(again, loaded.state()));
    CHECK(SameCalibration(again, loaded.persistent_data()));
  }
}

// #317: a restore that failed at power-up leaves the calibration in the
// mirror only. A recalibration copies it back to the settings sector before
// the mirror is erased, so a cut at any point keeps a calibration.
void TestMirrorOnlyCopy() {
  test_checker.Start("TestMirrorOnlyCopy");
  const PersistentData old_calibration = Calibration(0.1f);
  const PersistentData new_calibration = Calibration(-0.1f);
  // Sector erase, four copied words, mirror erase, four mirror words, the
  // State's copy, sector erase, four calibration words, the state.
  for (int cut = 0; cut <= 17; ++cut) {
    Setup(old_calibration, 6);
    static uint8_t blank[kSectorSize];
    memset(blank, 255, sizeof(blank));
    Poke(kSector, blank, sizeof(blank));
    Settings s;
    TestFlashBudget() = 0;  // The restore fails.
    CHECK(s.Init(false));
    TestFlashBudget() = -1;
    CHECK(SameCalibration(s, old_calibration));
    CHECK(Flash::IsBlank(kSector, kSectorSize));
    memcpy(s.mutable_persistent_data()->adc_calibration,
        new_calibration.adc_calibration,
        sizeof(new_calibration.adc_calibration));
    TestFlashBudget() = cut;
    s.SavePersistentData();
    TestFlashBudget() = -1;

    Settings loaded;
    CHECK(loaded.Init(false));
    CHECK(!loaded.write_locked());
    CHECK(SameCalibration(
        loaded, cut <= 11 ? old_calibration : new_calibration));
    Settings again;
    CHECK(again.Init(false) && !again.write_locked());
    CHECK(SameCalibration(again, loaded.persistent_data()));
  }
}

void TestCalibrationWithoutState() {
  test_checker.Start("TestCalibrationWithoutState");
  const State defaults = Defaults();
  const PersistentData calibration = Calibration(0.08f);
  Setup(calibration, 3);
  static uint8_t blank[kSectorSize];
  memset(blank, 255, sizeof(blank));
  Poke(kSector + kCalibrationChunk, blank, kSectorSize - kCalibrationChunk);
  Settings s;
  CHECK(s.Init(false));  // Stock would run the factory test.
  CHECK(!s.write_locked());
  CHECK(SameState(s, defaults));
  CHECK(SameCalibration(s, calibration));
  CHECK(s.chunk_storage_.next_state_chunk_index_ == 2);
  CHECK(StockLoads(calibration, defaults));
}

void TestBlankSector() {
  test_checker.Start("TestBlankSector");
  const State defaults = Defaults();
  const PersistentData calibration = Calibration(0.12f);
  static uint8_t blank[kSectorSize];
  memset(blank, 255, sizeof(blank));
  // A new module: the factory test, and the factory values mirrored.
  {
    Wipe();
    Settings s;
    CHECK(!s.Init(false));
    CHECK(!s.write_locked());
    CHECK(MirrorHolds(Factory()));
    CHECK(StockLoads(Factory(), defaults));
    Wipe();
    Settings seed;
    CHECK(seed.Init(true));  // SEED held: no factory test, as stock.
  }
  // Erased, then the power went: the mirror's calibration comes back.
  {
    Setup(calibration, 3);
    Poke(kSector, blank, kSectorSize);
    Settings s;
    CHECK(s.Init(false));
    CHECK(!s.write_locked());
    CHECK(SameState(s, defaults));
    CHECK(SameCalibration(s, calibration));
    CHECK(StockLoads(calibration, defaults));
  }
  // A mirror that isn't blank but doesn't hold a calibration: damaged.
  for (int damage = 0; damage < 3; ++damage) {
    Setup(calibration, 3);
    Poke(kSector, blank, kSectorSize);
    if (damage == 0) {
      uint8_t byte = 0x5a;
      Poke(kMirror + 20, &byte, 1);
    } else if (damage == 1) {
      TestFlashDamage(kMirror + 32);
    } else {
      Poke(kMirror, blank, kSectorSize);
      TestFlashDamage(kMirror + 0x10000);
    }
    Take(&snapshot);
    Settings s;
    CHECK(s.Init(false));
    CHECK(s.write_locked());
    CHECK(SameCalibration(s, Factory()));
    CHECK(Unchanged(snapshot));
  }
  // With a readable sector, a damaged mirror is ignored, then rewritten.
  for (int damage = 0; damage < 2; ++damage) {
    const State saved = Setup(calibration, 3);
    if (damage) {
      TestFlashDamage(kMirror + 64);
    } else {
      uint8_t byte = 0x5a;
      Poke(kMirror + 100, &byte, 1);
    }
    Take(&snapshot);
    Settings s;
    CHECK(s.Init(false));
    CHECK(!s.write_locked());
    CHECK(SameState(s, saved));
    CHECK(Unchanged(snapshot));
    const uint32_t erases = TestFlashErases();
    s.SavePersistentData();
    CHECK(TestFlashErases() == erases + 2);
    CHECK(TestFlash().num_damaged == 0);
    CHECK(MirrorHolds(calibration));
  }
}

void TestWriteLock() {
  test_checker.Start("TestWriteLock");
  const PersistentData calibration = Calibration(0.1f);
  Setup(calibration, 5);
  LoseCalibration(0);
  Take(&snapshot);
  Settings s;
  CHECK(s.Init(false) && s.write_locked());
  // Saves, option changes and calibration apply in RAM only.
  for (int i = 0; i < kStateChunks + 5; ++i) {
    s.mutable_state()->media = i & 3;
    s.SaveState();
  }
  s.mutable_state()->gate_output_mode = 1;
  s.mutable_state()->assignable_cv_destination = 2;
  s.SaveState();
  s.mutable_persistent_data()->adc_calibration[0].offset = 0.8f;
  s.SavePersistentData();
  CHECK(s.state().gate_output_mode == 1);
  CHECK(s.persistent_data().adc_calibration[0].offset == 0.8f);
  // Every way in to the flash.
  CHECK(!s.chunk_storage_.MirrorPersistentData());
  s.chunk_storage_.Recover(&s.persistent_data_, &s.state_);
  CHECK(!s.chunk_storage_.EraseSector(15, kSector));
  CHECK(!s.chunk_storage_.EraseSector(14, kMirror));
  uint8_t word[32];
  memset(word, 0, sizeof(word));
  CHECK(!s.chunk_storage_.ProgramWord(StateChunk(20), word));
  CHECK(s.write_locked());
  CHECK(Unchanged(snapshot));
  CHECK(TestFlash().num_damaged == 2);
}

void TestRepair() {
  test_checker.Start("TestRepair");
  const State defaults = Defaults();
  const PersistentData calibration = Calibration(0.1f);
  // Both copies lost: the factory values, mirrored first.
  for (int damage = 0; damage < 2; ++damage) {
    Setup(calibration, 5);
    LoseCalibration(damage);
    Settings s;
    CHECK(s.Init(true));
    CHECK(s.repair() == STORAGE_REPAIR_CALIBRATION_RESET);
    CHECK(!s.write_locked());
    CHECK(TestFlash().num_damaged == 0);
    CHECK(SameCalibration(s, Factory()));
    CHECK(SameState(s, defaults));
    CHECK(MirrorHolds(Factory()));
    CHECK(StockLoads(Factory(), defaults));
    Settings loaded;
    CHECK(loaded.Init(false) && !loaded.write_locked());
    CHECK(loaded.repair() == STORAGE_REPAIR_NONE);
    // Saves work again.
    loaded.mutable_state()->media = 1;
    loaded.SaveState();
    CHECK(loaded.chunk_storage_.next_state_chunk_index_ == 3);
    CHECK(TestFlash().wide_sectors == 0);
  }
  // A healthy sector: as stock, the calibration stays and the state resets.
  {
    Setup(calibration, 5);
    Settings s;
    CHECK(s.Init(true));
    CHECK(s.repair() == STORAGE_REPAIR_NONE);
    CHECK(SameCalibration(s, calibration));
    CHECK(SameState(s, defaults));
    CHECK(StockLoads(calibration, defaults));
  }
}

void TestRepairFailures() {
  test_checker.Start("TestRepairFailures");
  const PersistentData calibration = Calibration(0.1f);
  // Mirror erase refused: the settings sector isn't erased.
  {
    Setup(calibration, 5);
    LoseCalibration(0);
    Take(&snapshot);
    TestFlashFailures() = 1000;
    Settings s;
    CHECK(s.Init(true));
    TestFlashFailures() = 0;
    CHECK(s.repair() == STORAGE_REPAIR_FAILED);
    CHECK(s.write_locked());
    CHECK(SameCalibration(s, Factory()));
    snapshot.erases = TestFlashErases();
    CHECK(Unchanged(snapshot));
    s.SaveState();
    CHECK(Unchanged(snapshot));
  }
  // Erases that report success but leave the sector as it was.
  {
    Setup(calibration, 5);
    LoseCalibration(1);
    TestFlashStuckErases() = 1000;
    const uint32_t overwrites = TestFlashOverwrites();
    Settings s;
    CHECK(s.Init(true));
    TestFlashStuckErases() = 0;
    CHECK(s.repair() == STORAGE_REPAIR_FAILED);
    CHECK(s.write_locked());
    CHECK(TestFlashOverwrites() == overwrites);
    Settings again;
    CHECK(again.Init(false) && again.write_locked());
  }
  // Programs refused after the mirror erase: still guarded, and the next
  // try succeeds.
  {
    Setup(calibration, 5);
    LoseCalibration(0);
    TestFlashBudget() = 1;
    Settings s;
    CHECK(s.Init(true));
    TestFlashBudget() = -1;
    CHECK(s.repair() == STORAGE_REPAIR_FAILED);
    CHECK(s.write_locked());
    Settings guarded;
    CHECK(guarded.Init(false) && guarded.write_locked());
    Settings again;
    CHECK(again.Init(true));
    CHECK(again.repair() == STORAGE_REPAIR_CALIBRATION_RESET);
  }
}

void TestRepairPowerLoss() {
  test_checker.Start("TestRepairPowerLoss");
  const State defaults = Defaults();
  const PersistentData calibration = Calibration(0.1f);
  // Mirror erase, four mirror words, the State's copy, sector erase, four
  // calibration words, the state. Once the mirror holds the factory values,
  // every boot restores them (with the states, while the sector is
  // unerased); before that the module stays guarded.
  for (int cut = 0; cut <= 12; ++cut) {
    const State saved = Setup(calibration, 5);
    LoseCalibration(0);
    TestFlashBudget() = cut;
    Settings s;
    CHECK(s.Init(true));
    TestFlashBudget() = -1;
    CHECK(s.repair() == (cut == 12
        ? STORAGE_REPAIR_CALIBRATION_RESET
        : STORAGE_REPAIR_FAILED));
    Settings loaded;
    CHECK(loaded.Init(false));  // Never the factory test.
    CHECK(loaded.write_locked() == (cut < 5));
    CHECK(SameCalibration(loaded, Factory()));
    CHECK(SameState(loaded, cut == 5 || cut == 6 ? saved : defaults));
    // Another try always succeeds.
    Settings again;
    CHECK(again.Init(true));
    CHECK(!again.write_locked());
    CHECK(StockLoads(Factory(), defaults));
  }
}

void TestMirrorWrites() {
  test_checker.Start("TestMirrorWrites");
  const PersistentData calibration = Calibration(0.1f);
  // A module updated from a firmware without the mirror loads as before.
  Setup(calibration, 5);
  static uint8_t blank[kSectorSize];
  memset(blank, 255, sizeof(blank));
  Poke(kMirror, blank, kSectorSize);
  Take(&snapshot);
  Settings s;
  CHECK(s.Init(false));
  CHECK(!s.write_locked());
  CHECK(Unchanged(snapshot));
  // Its next rewrite writes the mirror once.
  uint32_t erases = TestFlashErases();
  while (s.chunk_storage_.next_state_chunk_index_ <= kStateChunks) {
    s.SaveState();
  }
  CHECK(TestFlashErases() == erases);
  s.SaveState();
  CHECK(TestFlashErases() == erases + 2);
  CHECK(MirrorHolds(calibration));
  CHECK(TestFlash().wide_sectors == 0);
  static uint8_t mirror[kSectorSize];
  Peek(mirror, kMirror, kSectorSize);
  erases = TestFlashErases();
  while (s.chunk_storage_.next_state_chunk_index_ <= kStateChunks) {
    s.SaveState();
  }
  s.SaveState();
  CHECK(TestFlashErases() == erases + 1);
  static uint8_t now[kSectorSize];
  Peek(now, kMirror, kSectorSize);
  CHECK(!memcmp(now, mirror, kCalibrationChunk));
  // A failed mirror write leaves the settings sector alone; the save is
  // held in RAM, retried at the next save, and nothing locks.
  const PersistentData recalibrated = Calibration(-0.05f);
  memcpy(s.mutable_persistent_data()->adc_calibration,
      recalibrated.adc_calibration, sizeof(recalibrated.adc_calibration));
  Take(&snapshot);
  TestFlashFailures() = 1000;
  s.SavePersistentData();
  TestFlashFailures() = 0;
  snapshot.erases = TestFlashErases();
  CHECK(Unchanged(snapshot));
  CHECK(!s.write_locked());
  s.SaveState();
  CHECK(s.chunk_storage_.next_state_chunk_index_ == 2);
  CHECK(MirrorHolds(recalibrated));
  Settings loaded;
  CHECK(loaded.Init(false));
  CHECK(SameCalibration(loaded, recalibrated));
  // A clean calibration that differs from an older mirror wins, and is
  // mirrored before the erase: a cut right after it restores it.
  const PersistentData older = Calibration(-0.1f);
  Setup(older, 1);
  uint8_t chunk[kCalibrationChunk];
  Peek(chunk, kMirror, sizeof(chunk));
  Setup(calibration, 5);
  Poke(kMirror, chunk, sizeof(chunk));
  Settings current;
  CHECK(current.Init(false) && !current.write_locked());
  CHECK(SameCalibration(current, calibration));
  TestFlashBudget() = 6;
  current.SavePersistentData();
  TestFlashBudget() = -1;
  CHECK(MirrorHolds(calibration));
  Settings restored;
  CHECK(restored.Init(false) && !restored.write_locked());
  CHECK(SameCalibration(restored, calibration));
}

// A recalibration in range is saved in both copies. One out of range is
// refused: the stored calibration stays in RAM and in the settings sector,
// the mirror is not written, and a damaged sector takes the mirror's.
void TestOutOfRangeRecalibration() {
  test_checker.Start("TestOutOfRangeRecalibration");
  const PersistentData calibration = Calibration(0.1f);
  const PersistentData recalibrated = Calibration(-0.05f);
  PersistentData wild = recalibrated;
  wild.adc_calibration[CV_ADC_CHANNEL_TIME].offset *= 3.0f;
  for (int damaged = 0; damaged < 2; ++damaged) {
    Setup(calibration, 5);
    Settings s;
    CHECK(s.Init(false));
    memcpy(s.mutable_persistent_data()->adc_calibration,
        recalibrated.adc_calibration, sizeof(recalibrated.adc_calibration));
    CHECK(s.SavePersistentData());
    CHECK(SameCalibration(s, recalibrated));
    CHECK(MirrorHolds(recalibrated));
    static uint8_t mirror[kSectorSize];
    Peek(mirror, kMirror, kSectorSize);
    const uint32_t erases = TestFlashErases();
    if (damaged) {
      TestFlashDamage(kSector);
    }
    memcpy(s.mutable_persistent_data()->adc_calibration,
        wild.adc_calibration, sizeof(wild.adc_calibration));
    CHECK(!s.SavePersistentData());
    CHECK(SameCalibration(s, recalibrated));
    CHECK(TestFlashErases() == erases + 1);
    static uint8_t now[kSectorSize];
    Peek(now, kMirror, kSectorSize);
    CHECK(!memcmp(now, mirror, kCalibrationChunk));
    Settings loaded;
    CHECK(loaded.Init(false) && !loaded.write_locked());
    CHECK(SameCalibration(loaded, recalibrated));
    CHECK(StockLoads(recalibrated, loaded.state()));
  }
}

void TestLowSupply() {
  test_checker.Start("TestLowSupply");
  const PersistentData calibration = Calibration(0.1f);
  const PersistentData new_calibration = Calibration(-0.1f);
  // Init starts the PVD at level 6, and leaves the rest of PWR_CR1 alone.
  TestFlashPowerUp();
  Setup(calibration, 4);
  CHECK(TestFlash().pwr.CR1 == \
      (PWR_CR1_RESET | PWR_CR1_PLS_LEV6 | PWR_CR1_PVDEN));
  // A new module powered up on a low supply: nothing written, the factory
  // test runs.
  {
    Wipe();
    Take(&snapshot);
    TestFlashPowerUp();
    TestFlash().supply_low = true;
    Settings s;
    CHECK(!s.Init(false));
    CHECK(Unchanged(snapshot));
    TestFlash().supply_low = false;
  }
  // State saves are skipped while the supply is low, and resume where they
  // left off when it comes back.
  {
    Setup(calibration, 4);
    Settings s;
    CHECK(s.Init(false));
    const uint16_t next = s.chunk_storage_.next_state_chunk_index_;
    Take(&snapshot);
    TestFlash().supply_low = true;
    for (int i = 0; i < kStateChunks + 5; ++i) {
      s.mutable_state()->gain = uint8_t(i);
      s.SaveState();
    }
    CHECK(Unchanged(snapshot));
    CHECK(s.chunk_storage_.next_state_chunk_index_ == next);
    TestFlash().supply_low = false;
    s.mutable_state()->gain = 99;
    s.SaveState();
    CHECK(s.chunk_storage_.next_state_chunk_index_ == next + 1);
    CHECK(TestFlashErases() == snapshot.erases);
    Settings loaded;
    CHECK(loaded.Init(false) && !loaded.write_locked());
    CHECK(SameState(loaded, s.state()));
    CHECK(StockLoads(calibration, s.state()));
  }
  // A calibration save refused before the mirror erase: nothing written,
  // and the next save once the supply is back rewrites the sector.
  {
    const State saved = Setup(calibration, 4);
    Settings s;
    CHECK(s.Init(false));
    memcpy(s.mutable_persistent_data()->adc_calibration,
        new_calibration.adc_calibration,
        sizeof(new_calibration.adc_calibration));
    Take(&snapshot);
    TestFlash().supply_low = true;
    s.SavePersistentData();
    CHECK(Unchanged(snapshot));
    Settings loaded;
    CHECK(loaded.Init(false) && !loaded.write_locked());
    CHECK(SameCalibration(loaded, calibration));
    CHECK(SameState(loaded, saved));
    TestFlash().supply_low = false;
    s.SaveState();
    CHECK(s.chunk_storage_.next_state_chunk_index_ == 2);
    Settings again;
    CHECK(again.Init(false) && SameCalibration(again, new_calibration));
    CHECK(SameState(again, s.state()));
  }
  CHECK(TestFlash().low_supply_writes == 0);
}

void TestSupplyDrop() {
  test_checker.Start("TestSupplyDrop");
  const PersistentData old_calibration = Calibration(0.1f);
  const PersistentData new_calibration = Calibration(-0.1f);
  TestFlashPowerUp();
  // The supply drops after each operation of a calibration save: the save
  // stops there, and the boot guard reads what is left as it reads a power
  // cut at the same point.
  for (int drop = 1; drop <= 11; ++drop) {
    const State saved = Setup(old_calibration, 6);
    Settings s;
    CHECK(s.Init(false));
    memcpy(s.mutable_persistent_data()->adc_calibration,
        new_calibration.adc_calibration,
        sizeof(new_calibration.adc_calibration));
    TestFlash().supply_budget = drop;
    s.SavePersistentData();
    CHECK(TestFlash().supply_low);
    CHECK(s.chunk_storage_.next_state_chunk_index_ == 0xffff);
    TestFlash().supply_low = false;
    TestFlash().supply_budget = 0;

    Settings loaded;
    CHECK(loaded.Init(false));  // Never the factory test.
    CHECK(!loaded.write_locked());
    // The State's copy in the mirror outlives the sector's erase (#453).
    CHECK(SameState(loaded, saved));
    CHECK(SameCalibration(
        loaded, drop <= 6 ? old_calibration : new_calibration));
    // The interrupted save completes on the next one.
    s.SaveState();
    CHECK(s.chunk_storage_.next_state_chunk_index_ == 2);
    Settings again;
    CHECK(again.Init(false) && !again.write_locked());
    CHECK(SameCalibration(again, new_calibration));
    CHECK(SameState(again, s.state()));
    CHECK(StockLoads(new_calibration, s.state()));
  }
  // A repair with the supply low fails without writing, and stays guarded;
  // the next one with the supply back succeeds.
  {
    Setup(old_calibration, 5);
    LoseCalibration(0);
    Take(&snapshot);
    TestFlash().supply_low = true;
    Settings s;
    CHECK(s.Init(true));
    CHECK(s.repair() == STORAGE_REPAIR_FAILED);
    CHECK(s.write_locked());
    CHECK(Unchanged(snapshot));
    TestFlash().supply_low = false;
    Settings again;
    CHECK(again.Init(true));
    CHECK(again.repair() == STORAGE_REPAIR_CALIBRATION_RESET);
    CHECK(!again.write_locked());
  }
  CHECK(TestFlash().low_supply_writes == 0);
}

bool SaveCalibration(Settings* settings, const PersistentData& requested) {
  Calibrator calibrator;
  calibrator.settings_ = settings;
  memcpy(calibrator.calibration_data_, requested.adc_calibration,
      sizeof(requested.adc_calibration));
  return calibrator.Save();
}

void TestCalibrationSaveRefusal() {
  test_checker.Start("TestCalibrationSaveRefusal");
  const PersistentData old = Calibration(0.1f);
  const PersistentData requested = Calibration(-0.1f);
  Setup(old, 4);
  Settings low;
  CHECK(low.Init(false));
  Take(&snapshot);
  TestFlash().supply_low = true;
  CHECK(!SaveCalibration(&low, requested));
  CHECK(SameCalibration(low, old));
  CHECK(Unchanged(snapshot));
  TestFlash().supply_low = false;
  Settings rebooted;
  CHECK(rebooted.Init(false));
  CHECK(SameCalibration(rebooted, low.persistent_data()));

  Setup(old, 4);
  LoseCalibration(0);
  Settings locked;
  CHECK(locked.Init(false) && locked.write_locked());
  *locked.mutable_persistent_data() = old;
  Take(&snapshot);
  CHECK(!SaveCalibration(&locked, requested));
  CHECK(SameCalibration(locked, old));
  CHECK(Unchanged(snapshot));
}

void TestCalibrationSavePrecedence() {
  test_checker.Start("TestCalibrationSavePrecedence");
  const PersistentData old = Calibration(0.1f);
  const PersistentData requested = Calibration(-0.1f);
  for (int drop = 1; drop <= 12; ++drop) {
    Setup(old, 6);
    Settings live;
    CHECK(live.Init(false));
    TestFlash().supply_budget = drop;
    CHECK(SaveCalibration(&live, requested) == (drop == 12));
    CHECK(SameCalibration(live, drop <= 6 ? old : requested));
    TestFlash().supply_low = false;
    TestFlash().supply_budget = 0;
    Settings rebooted;
    CHECK(rebooted.Init(false));
    CHECK(SameCalibration(rebooted, live.persistent_data()));
  }

  Defaults();
  uint8_t factory_chunk[kCalibrationChunk];
  Peek(factory_chunk, kSector, sizeof(factory_chunk));
  Setup(old, 4);
  Poke(kSector, factory_chunk, sizeof(factory_chunk));
  TestFlash().supply_low = true;
  Settings live;
  CHECK(live.Init(false));
  CHECK(!SaveCalibration(&live, requested));
  Settings rebooted;
  CHECK(rebooted.Init(false));
  CHECK(SameCalibration(live, old));
  CHECK(SameCalibration(rebooted, live.persistent_data()));
  TestFlash().supply_low = false;

  // A refused boot repair left the custom calibration only in the mirror.
  // An out-of-range save must not replace it with the factory primary.
  PersistentData wild = requested;
  wild.adc_calibration[CV_ADC_CHANNEL_PITCH].scale *= 2.0f;
  CHECK(!SaveCalibration(&live, wild));
  Settings after_rejection;
  CHECK(after_rejection.Init(false));
  CHECK(SameCalibration(live, old));
  CHECK(SameCalibration(after_rejection, old));
  CHECK(MirrorHolds(old));

  Wipe();
  TestFlash().supply_low = true;
  Settings blank;
  CHECK(!blank.Init(false));
  TestFlash().supply_low = false;
  Take(&snapshot);
  CHECK(!SaveCalibration(&blank, wild));
  CHECK(SameCalibration(blank, Factory()));
  CHECK(Unchanged(snapshot));
}

const uint32_t kStaleFlag = 0x00040000;  // PGSERR

// Raises the flag again once the next write starts, for the one after it.
void StaleFlagAfterWrite() {
  TestFlashErrors() = kStaleFlag;
  TestFlash().on_write = NULL;
}

typedef ChunkStorage<15, 14, PersistentData, State> Storage;

struct Records {
  PersistentData calibration;
  State state;
};

void Fill(Records* r, int seed) {
  memset(r, 0, sizeof(*r));
  for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
    r->calibration.adc_calibration[i].scale = -2.5f - 0.125f * i;
    r->calibration.adc_calibration[i].offset = 0.75f + 0.0625f * i;
  }
  r->state.media = seed & 3;
  r->state.gain = uint8_t(seed);
}

// The records the firmware loads at the next start.
bool Loads(const Records& expected) {
  Records loaded;
  memset(&loaded, 0, sizeof(loaded));
  Storage storage;
  return storage.Init(&loaded.calibration, &loaded.state) == STORAGE_OK && \
      !memcmp(&loaded.calibration, &expected.calibration,
          sizeof(PersistentData)) && \
      !memcmp(&loaded.state, &expected.state, sizeof(State));
}

int StateRecords() {
  int count = 0;
  while (count < kStateChunks) {
    const uint8_t* chunk = reinterpret_cast<const uint8_t*>(
        StateChunk(count + 1));
    if (chunk[0] == 0xff && chunk[1] == 0xff && chunk[2] == 0xff && \
        chunk[3] == 0xff) {
      break;
    }
    ++count;
  }
  return count;
}

// A blank sector, then saves until the next one rewrites it.
void FillSector(Storage* storage, Records* r) {
  Wipe();
  Fill(r, 0);
  storage->Init(&r->calibration, &r->state);
  while (StateRecords() < kStateChunks) {
    storage->SaveState();
  }
}

void TestStaleErrorFlag() {
  test_checker.Start("TestStaleErrorFlag");
  // An error flag left by an earlier operation: stmlib's rewrite skips the
  // erase and programs the records over the old ones. (The masked reader
  // clears the ECC flags its own reads raise.)
  {
    Storage storage;
    Records r;
    FillSector(&storage, &r);
    stmlib::ChunkStorage<15, PersistentData, State> stock;
    stock.Init(&r.calibration, &r.state);
    const uint32_t overwrites = TestFlashOverwrites();
    TestFlashErrors() = kStaleFlag;
    const int wide = TestFlash().wide_sectors;
    stock.SavePersistentData();
    TestFlash().wide_sectors = wide;  // stmlib names the sector 15.
    CHECK(TestFlashOverwrites() > overwrites);
    TestFlashErrors() = 0;
  }
  // The Beads storage clears the flag first: one erase, no overwrite.
  Storage storage;
  Records r;
  FillSector(&storage, &r);
  r.state.media = 1;
  const uint32_t overwrites = TestFlashOverwrites();
  const uint32_t erases = TestFlashErases();
  const uint32_t refusals = TestFlashRefusals();
  // Before the mirror's State copy, and again before the erase.
  TestFlashErrors() = kStaleFlag;
  TestFlash().on_write = &StaleFlagAfterWrite;
  storage.SaveState();
  CHECK(TestFlash().on_write == NULL);
  CHECK(TestFlashErrors() == 0);
  CHECK(TestFlashRefusals() == refusals);
  CHECK(TestFlashOverwrites() == overwrites);
  CHECK(TestFlashErases() == erases + 1);
  CHECK(StateRecords() == 1);
  CHECK(Loads(r));
  // The same on an ordinary save, which appends a record.
  r.state.media = 2;
  TestFlashErrors() = kStaleFlag;
  storage.SaveState();
  CHECK(TestFlashRefusals() == refusals);
  CHECK(TestFlashOverwrites() == overwrites);
  CHECK(StateRecords() == 2);
  CHECK(Loads(r));
}

void TestFailedErase() {
  test_checker.Start("TestFailedErase");
  for (int stuck = 0; stuck < 2; ++stuck) {
    Storage storage;
    Records r;
    FillSector(&storage, &r);
    const Records old = r;
    r.state.media = 1;
    const uint32_t overwrites = TestFlashOverwrites();
    // Every attempt refused, or reported done with the sector unchanged.
    if (stuck) {
      TestFlashStuckErases() = 100;
    } else {
      TestFlashFailures() = 100;
    }
    storage.SaveState();
    TestFlashStuckErases() = 0;
    TestFlashFailures() = 0;
    // Nothing programmed over the old records, which still load.
    CHECK(TestFlashOverwrites() == overwrites);
    CHECK(Loads(old));
    // The settings stay in RAM and the next save rewrites the sector.
    storage.SaveState();
    CHECK(TestFlashOverwrites() == overwrites);
    CHECK(StateRecords() == 1);
    CHECK(Loads(r));
  }
}

void TestRetryIncompleteErase() {
  test_checker.Start("TestRetryIncompleteErase");
  const PersistentData calibration = Calibration(0.1f);
  Setup(calibration, 5);
  Settings s;
  CHECK(s.Init(false));
  const uint32_t erases = TestFlashErases();
  TestFlashStuckErases() = 1;
  CHECK(s.SavePersistentData());
  CHECK(TestFlashErases() == erases + 2);
  CHECK(StockLoads(calibration, s.state()));
}

void TestNonBlankSlot() {
  test_checker.Start("TestNonBlankSlot");
  // A record is never programmed over a free chunk that isn't blank.
  Wipe();
  Storage storage;
  Records r;
  Fill(&r, 0);
  storage.Init(&r.calibration, &r.state);
  storage.SaveState();
  reinterpret_cast<uint8_t*>(StateChunk(StateRecords() + 1))[5] = 0;
  r.state.media = 1;
  const uint32_t overwrites = TestFlashOverwrites();
  storage.SaveState();
  CHECK(TestFlashOverwrites() == overwrites);
  CHECK(StateRecords() == 1);
  CHECK(Loads(r));
}

void TestFailedProgram() {
  test_checker.Start("TestFailedProgram");
  for (int failures = 1; failures <= 100; failures += 99) {
    Wipe();
    Storage storage;
    Records r;
    Fill(&r, 0);
    storage.Init(&r.calibration, &r.state);
    r.state.media = 1;
    storage.SaveState();
    const Records old = r;
    const int records = StateRecords();
    r.state.media = 2;
    const uint32_t overwrites = TestFlashOverwrites();
    TestFlashFailures() = failures;
    storage.SaveState();
    TestFlashFailures() = 0;
    CHECK(TestFlashOverwrites() == overwrites);
    if (failures == 1) {
      // A refused program is retried in place.
      CHECK(StateRecords() == records + 1);
      CHECK(Loads(r));
    } else {
      // Refused every time: the previous record still loads.
      CHECK(Loads(old));
      storage.SaveState();
      CHECK(TestFlashOverwrites() == overwrites);
      CHECK(StateRecords() == 1);
      CHECK(Loads(r));
    }
  }
}

void TestMatchesStmlib() {
  test_checker.Start("TestMatchesStmlib");
  // Normal saves leave the sector byte for byte as stmlib's storage does.
  static uint8_t ours[kSectorSize];
  for (int pass = 0; pass < 2; ++pass) {
    Wipe();
    Records r;
    Fill(&r, 0);
    if (pass == 0) {
      Storage storage;
      storage.Init(&r.calibration, &r.state);
      for (int i = 0; i < kStateChunks + 10; ++i) {
        r.state.media = i & 3;
        r.state.gain = uint8_t(i);
        storage.SaveState();
      }
      storage.SavePersistentData();
      memcpy(ours, reinterpret_cast<const void*>(kSector), kSectorSize);
    } else {
      const int wide = TestFlash().wide_sectors;
      stmlib::ChunkStorage<15, PersistentData, State> storage;
      storage.Init(&r.calibration, &r.state);
      for (int i = 0; i < kStateChunks + 10; ++i) {
        r.state.media = i & 3;
        r.state.gain = uint8_t(i);
        storage.SaveState();
      }
      storage.SavePersistentData();
      TestFlash().wide_sectors = wide;  // stmlib names the sector 15.
      CHECK(!memcmp(ours, reinterpret_cast<const void*>(kSector),
          kSectorSize));
    }
  }
}

void OnUnmaskedRead(int) {
  printf("ERROR: %s: unmasked read of a damaged flash word\n",
      test_checker.test());
  fflush(stdout);
  _exit(1);
}

int main() {
  setbuf(stdout, NULL);
  void* bank_2 = reinterpret_cast<void*>(0x08100000);
  if (!CHECK(mmap(bank_2, 0x100000, PROT_READ | PROT_WRITE,
      MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == bank_2)) {
    return 1;
  }
  TestFlashGuard(&OnUnmaskedRead);
  TestMaskedReader();
  TestReadIntoRecords();
  TestCalibrationFromMirror();
  TestRestoredCalibrationChoice();
  TestFactoryCalibrationGuard();
  TestCalibrationLost();
  TestImplausibleCalibrationWithoutMirror();
  TestFactoryPrimaryInterruptedRecalibration();
  TestAppendAfterBlankGap();
  TestAppendBeforeUnreadableState();
  TestStateTerminator();
  TestUnreadableTerminatorRewritten();
  TestRolloverKeepsState();
  TestStaleMirrorCopy();
  TestMirrorRecovery();
  TestInterruptedAppend();
  TestInterruptedRewrite();
  TestMirrorOnlyCopy();
  TestCalibrationWithoutState();
  TestBlankSector();
  TestWriteLock();
  TestRepair();
  TestRepairFailures();
  TestRepairPowerLoss();
  TestMirrorWrites();
  TestOutOfRangeRecalibration();
  TestLowSupply();
  TestSupplyDrop();
  TestCalibrationSaveRefusal();
  TestCalibrationSavePrecedence();
  TestStaleErrorFlag();
  TestFailedErase();
  TestRetryIncompleteErase();
  TestNonBlankSlot();
  TestFailedProgram();
  TestMatchesStmlib();
  test_checker.Start("main");
  CHECK(TestFlash().violations == 0);
  CHECK(TestFlash().wide_sectors == 0);
  return test_checker.failures() ? 1 : 0;
}
