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
#include <vector>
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

bool MirrorUnchanged(const Snapshot& s) {
  static uint8_t mirror[kSectorSize];
  Peek(mirror, kMirror, sizeof(mirror));
  return !memcmp(mirror, s.mirror, sizeof(mirror));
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
  s.chunk_storage_.set_calibration_check(NULL, NULL, NULL);
  memcpy(s.mutable_persistent_data()->adc_calibration,
      calibration.adc_calibration, sizeof(calibration.adc_calibration));
  s.chunk_storage_.SavePersistentData();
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

bool SaveCalibration(Settings* settings, const PersistentData& requested) {
  Calibrator calibrator;
  calibrator.settings_ = settings;
  memcpy(calibrator.calibration_data_, requested.adc_calibration,
      sizeof(requested.adc_calibration));
  return calibrator.Save();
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
  // invalid, unusable or blank: the guarded state.
  for (int mirror = 0; mirror < 4; ++mirror) {
    for (int damage = 0; damage < 2; ++damage) {
      PersistentData wild = calibration;
      wild.adc_calibration[CV_ADC_CHANNEL_SHAPE].scale = 0.0f;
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

// Values no CV can use, with no usable mirror: the guarded state, until
// SEED at power-up writes the factory values.
void TestUnusableCalibrationWithoutMirror() {
  test_checker.Start("TestUnusableCalibrationWithoutMirror");
  const State defaults = Defaults();
  for (int value = 0; value < 4; ++value) {
    PersistentData wild = Factory();
    AdcCalibrationData* c = &wild.adc_calibration[CV_ADC_CHANNEL_PITCH];
    if (value == 0) {
      c->offset = __builtin_nanf("");
    } else if (value == 1) {
      c->scale = __builtin_nanf("");
    } else if (value == 2) {
      c->scale = -__builtin_inff();
    } else {
      c->scale = 0.0f;
    }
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

// A real unit's stock calibration: an out-of-tolerance part leaves its
// DENSITY offset 40% from the factory value.
const float kOutOfToleranceUnit[CV_ADC_CHANNEL_LAST][2] = {
  { -2.0f, 0.995747983455658f },
  { -2.080012798309326f, 0.6002539396286011f },
  { -120.13932037353516f, 59.686527252197266f },
  { -3.200000047683716f, 1.610964059829712f },
  { -3.200000047683716f, 1.608087420463562f },
  { -3.200000047683716f, 1.6073989868164062f },
};

PersistentData OutOfToleranceUnit() {
  PersistentData data = Factory();
  for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
    data.adc_calibration[i].scale = kOutOfToleranceUnit[i][0];
    data.adc_calibration[i].offset = kOutOfToleranceUnit[i][1];
  }
  return data;
}

// Factory values but for the DENSITY offset.
PersistentData DensityOffset(float offset) {
  PersistentData data = Factory();
  data.adc_calibration[CV_ADC_CHANNEL_DENSITY].offset = offset;
  return data;
}

// A calibration over 25% off with a blank mirror loads and saves as on
// stock; the 25% still refuses a new one.
void TestStockCalibrationOutOfRange() {
  test_checker.Start("TestStockCalibrationOutOfRange");
  const PersistentData in_range_stock = DensityOffset(0.751f);
  // The real unit's, 25.1% and 24.9% off, fresh from stock (no mirror).
  for (int i = 0; i < 3; ++i) {
    const PersistentData stock = i == 0
        ? OutOfToleranceUnit()
        : DensityOffset(i == 1 ? 0.749f : 0.751f);
    CHECK(Settings::CalibrationPlausible(stock, Factory()) == (i == 2));
    const State saved = Setup(stock, 5);
    static uint8_t blank[kSectorSize];
    memset(blank, 255, sizeof(blank));
    Poke(kMirror, blank, sizeof(blank));
    Take(&snapshot);
    Settings s;
    CHECK(s.Init(false) && !s.write_locked());
    CHECK(s.repair() == STORAGE_REPAIR_NONE);
    CHECK(SameCalibration(s, stock));
    CHECK(SameState(s, saved));
    CHECK(Unchanged(snapshot));
    // Saves go on, and the sector's rewrite mirrors it.
    s.mutable_state()->gain = 77;
    CHECK(s.SaveState());
    while (s.chunk_storage_.next_state_chunk_index_ <= kStateChunks) {
      s.SaveState();
    }
    CHECK(s.SaveState() && s.chunk_storage_.next_state_chunk_index_ == 2);
    CHECK(MirrorHolds(stock));
    Settings again;
    CHECK(again.Init(false) && !again.write_locked());
    CHECK(SameCalibration(again, stock) && SameState(again, s.state()));
    CHECK(StockLoads(stock, s.state()));
    // A recalibration 25.1% off is refused, with no erase if the stored one
    // is out of range too; 24.9% off replaces it.
    const uint32_t erases = TestFlashErases();
    CHECK(!SaveCalibration(&again, DensityOffset(0.749f)));
    CHECK(SameCalibration(again, stock));
    const bool in_range = !memcmp(&stock, &in_range_stock, sizeof(stock));
    CHECK(TestFlashErases() == erases + in_range);
    // Refused values already in RAM give way to the stored ones.
    const PersistentData refused = DensityOffset(0.749f);
    memcpy(again.mutable_persistent_data()->adc_calibration,
        refused.adc_calibration, sizeof(refused.adc_calibration));
    CHECK(!again.SavePersistentData() && SameCalibration(again, stock));
    CHECK(SaveCalibration(&again, DensityOffset(0.751f)));
    Settings recalibrated;
    CHECK(recalibrated.Init(false) && !recalibrated.write_locked());
    CHECK(SameCalibration(recalibrated, DensityOffset(0.751f)));
    CHECK(MirrorHolds(DensityOffset(0.751f)));
  }
  // A mirror in range replaces a sector 25.1% off, not one 24.9% off.
  const PersistentData calibration = Calibration(0.1f);
  for (int i = 0; i < 2; ++i) {
    const PersistentData sector = DensityOffset(i ? 0.751f : 0.749f);
    Setup(sector, 1);
    uint8_t chunk[kCalibrationChunk];
    Peek(chunk, kSector, sizeof(chunk));
    const State saved = Setup(calibration, 5);
    Poke(kSector, chunk, sizeof(chunk));
    Settings s;
    CHECK(s.Init(false) && !s.write_locked());
    CHECK(SameCalibration(s, i == 0 ? calibration : sector));
    CHECK(SameState(s, saved));
  }
}

// A calibration chunk as another firmware writes it, with its own padding.
void PokeCalibration(uint32_t address, const PersistentData& data) {
  Settings s;
  uint8_t chunk[kCalibrationChunk];
  memset(chunk, 255, sizeof(chunk));
  const uint32_t tag = PersistentData::tag;
  const uint16_t size = sizeof(PersistentData);
  const uint16_t checksum = s.chunk_storage_.Checksum(&data, sizeof(data));
  memcpy(&chunk[0], &tag, 4);
  memcpy(&chunk[4], &size, 2);
  memcpy(&chunk[6], &checksum, 2);
  memcpy(&chunk[8], &data, sizeof(data));
  Poke(address, chunk, sizeof(chunk));
}

// The sector's calibration with no State, and the mirror's with a live one.
State SetupMirroredState(const PersistentData& calibration, int padding) {
  const State saved = Setup(calibration, 5);
  uint8_t state[kStateChunk];
  Peek(state, StateChunk(6), sizeof(state));
  static uint8_t blank[kSectorSize];
  memset(blank, 255, sizeof(blank));
  Poke(StateChunk(1), blank, kSectorSize - kCalibrationChunk);
  Poke(kMirror, blank, sizeof(blank));
  PersistentData padded = calibration;
  memset(padded.padding, padding, sizeof(padded.padding));
  PokeCalibration(kMirror, padded);
  Poke(MirrorStateChunk(1), state, sizeof(state));
  return saved;
}

// The sector's first State word can't be read, whatever is done to it.
void KeepFirstStateBad() {
  if (!TestFlashDamaged(StateChunk(1), StateChunk(2))) {
    TestFlashDamage(StateChunk(1));
  }
}

// A calibration out of range with the same record in the mirror: the State
// comes from there with no erase, and the next save rewrites the sector.
void TestOutOfRangePowerUp() {
  test_checker.Start("TestOutOfRangePowerUp");
  const PersistentData unit = OutOfToleranceUnit();
  // The sector's State lost in a cut, or its word bad for good.
  for (int bad_word = 0; bad_word < 2; ++bad_word) {
    const State saved = SetupMirroredState(unit, 0);
    if (bad_word) {
      TestFlashDamage(StateChunk(1));
      TestFlash().on_read = &KeepFirstStateBad;
    }
    Take(&snapshot);
    for (int i = 0; i < 4; ++i) {
      Settings s;
      CHECK(s.Init(false) && !s.write_locked());
      CHECK(SameCalibration(s, unit) && SameState(s, saved));
      CHECK(Unchanged(snapshot));
    }
    TestFlash().on_read = NULL;
    const uint32_t erases = TestFlashErases();
    Settings s;
    CHECK(s.Init(false));
    s.mutable_state()->gain = 77;
    CHECK(s.SaveState() && TestFlashErases() == erases + 1);
    CHECK(StockLoads(unit, s.state()));
  }
  // States that end at an unreadable word stay until the next save.
  {
    Setup(unit, 10);
    State last;
    Peek(&last, StateChunk(6) + 8, sizeof(last));
    TestFlashDamage(StateChunk(7));
    Take(&snapshot);
    Settings s;
    CHECK(s.Init(false) && !s.write_locked() && SameState(s, last));
    CHECK(Unchanged(snapshot));
    CHECK(s.SaveState() && TestFlash().num_damaged == 0);
    CHECK(StockLoads(unit, last));
  }
  // A mirrored State is stale beside the sector's own, even before an
  // unreadable word: it is retired, with no erase.
  for (int unreadable = 0; unreadable < 2; ++unreadable) {
    const State last = Setup(unit, 10);
    uint8_t state[kStateChunk];
    Peek(state, StateChunk(2), sizeof(state));
    Settings s;
    const int slot = FreeMirrorSlot(&s);
    Poke(MirrorStateChunk(slot), state, sizeof(state));
    State loaded = last;
    if (unreadable) {
      Peek(&loaded, StateChunk(6) + 8, sizeof(loaded));
      TestFlashDamage(StateChunk(7));
    }
    const uint32_t erases = TestFlashErases();
    CHECK(s.Init(false) && !s.write_locked() && SameState(s, loaded));
    CHECK(TestFlashErases() == erases && FreeMirrorSlot(&s) == slot + 2);
    State unused;
    uint16_t free_slot;
    CHECK(!s.chunk_storage_.ReadMirrorState(&unused, &free_slot));
  }
  // The sector's calibration lost: restored from the mirror, as in range.
  for (int lost = 0; lost < 2; ++lost) {
    const State saved = SetupMirroredState(unit, 0);
    if (lost) {
      TestFlashDamage(kSector + 64);
    } else {
      static uint8_t blank[kSectorSize];
      memset(blank, 255, sizeof(blank));
      Poke(kSector, blank, sizeof(blank));
    }
    Settings s;
    CHECK(s.Init(false) && !s.write_locked());
    CHECK(SameCalibration(s, unit) && SameState(s, saved));
    CHECK(StockLoads(unit, saved));
  }
  // A restore refused for a low supply, then a new calibration cut short:
  // one of the two is always in flash.
  for (int cut = 0; cut <= 17; ++cut) {
    SetupMirroredState(unit, 0);
    TestFlashDamage(kSector + 64);
    Settings s;
    TestFlash().supply_low = true;
    CHECK(s.Init(false) && SameCalibration(s, unit));
    TestFlash().supply_low = false;
    const PersistentData calibration = Calibration(0.1f);
    TestFlashBudget() = cut;
    SaveCalibration(&s, calibration);
    TestFlashBudget() = -1;
    Settings loaded;
    CHECK(loaded.Init(false) && !loaded.write_locked());
    if (!CHECK(SameCalibration(loaded, unit) ||
            SameCalibration(loaded, calibration))) {
      printf("  cut %d\n", cut);
    }
  }
  // SEED at power-up writes the default settings and keeps the calibration.
  {
    const State defaults = Defaults();
    SetupMirroredState(unit, 0);
    Settings s;
    CHECK(s.Init(true) && !s.write_locked());
    CHECK(s.repair() == STORAGE_REPAIR_NONE && StockLoads(unit, defaults));
  }
}

// Any other mirror beside a calibration out of range, or one no CV can use
// in the sector: the guarded state, with nothing written.
void TestOutOfRangeLocked() {
  test_checker.Start("TestOutOfRangeLocked");
  const State defaults = Defaults();
  const PersistentData unit = OutOfToleranceUnit();
  PersistentData unusable = Factory();
  unusable.adc_calibration[CV_ADC_CHANNEL_SIZE].scale = 0.0f;
  for (int i = 0; i < 4; ++i) {
    SetupMirroredState(unit, i == 0 ? 0x5a : 0);
    if (i == 1) {
      PokeCalibration(kMirror, DensityOffset(0.5f));
    } else if (i == 2) {
      PokeCalibration(kMirror, unusable);
    } else if (i == 3) {
      PokeCalibration(kSector, unusable);
    }
    Take(&snapshot);
    Settings s;
    CHECK(s.Init(false) && s.write_locked());
    CHECK(SameCalibration(s, Factory()) && SameState(s, defaults));
    s.SaveState();
    CHECK(!SaveCalibration(&s, Calibration(0.1f)));
    CHECK(Unchanged(snapshot));
    Settings repaired;
    CHECK(repaired.Init(true) && !repaired.write_locked());
    CHECK(repaired.repair() == STORAGE_REPAIR_CALIBRATION_RESET);
    CHECK(TestFlashErases() == snapshot.erases + 2);
    CHECK(StockLoads(Factory(), defaults));
  }
}

// A record as stock leaves it, or with a Drizzlet's bytes in its padding.
void SetupUnit(const PersistentData& unit, int padding) {
  Setup(unit, 0);
  static uint8_t blank[kSectorSize];
  memset(blank, 255, sizeof(blank));
  Poke(kMirror, blank, sizeof(blank));
  PersistentData record = unit;
  memset(record.padding, padding, sizeof(record.padding));
  PokeCalibration(kSector, record);
}

// A stored calibration's values, by their bits: the same as in
// settings_sector_test.py.
void TestStoredCalibrationBits() {
  test_checker.Start("TestStoredCalibrationBits");
  const struct { uint32_t bits; bool scale; bool offset; } values[] = {
    { 0x00000000, false, true },
    { 0x00000001, false, true },
    { 0x007fffff, false, true },
    { 0x00800000, true, true },
    { 0x7f7fffff, true, true },
    { 0x7f800000, false, false },
    { 0x7f800001, false, false },
    { 0x7fc00000, false, false },
  };
  for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); ++i) {
    for (int j = 0; j < 4; ++j) {
      const bool offset = j & 1;
      const uint32_t bits = values[i].bits | (j & 2 ? 0x80000000 : 0);
      SetupUnit(OutOfToleranceUnit(), 0);
      PersistentData stored = OutOfToleranceUnit();
      AdcCalibrationData* c = &stored.adc_calibration[CV_ADC_CHANNEL_SIZE];
      memcpy(offset ? &c->offset : &c->scale, &bits, sizeof(bits));
      PokeCalibration(kSector, stored);
      Settings s;
      CHECK(s.Init(false));
      const bool usable = offset ? values[i].offset : values[i].scale;
      const PersistentData expected = usable ? stored : Factory();
      if (!CHECK(s.write_locked() == !usable && !memcmp(
          s.persistent_data().adc_calibration, expected.adc_calibration,
          sizeof(expected.adc_calibration)))) {
        printf("  %s 0x%08x\n", offset ? "offset" : "scale", bits);
      }
    }
  }
}

// Bank 2's settings and mirror, with their unreadable words.
struct Bank {
  Snapshot data;
  uint32_t damaged[kTestDamagedWordsMax];
  int num_damaged;
};

void TakeBank(Bank* b) {
  Take(&b->data);
  b->num_damaged = TestFlash().num_damaged;
  memcpy(b->damaged, TestFlash().damaged, sizeof(b->damaged));
}

void RestoreBank(const Bank& b) {
  TestFlashRepairAll();
  Poke(kSector, b.data.sector, kSectorSize);
  Poke(kMirror, b.data.mirror, kSectorSize);
  for (int i = 0; i < b.num_damaged; ++i) {
    TestFlashDamage(b.damaged[i]);
  }
}

// Saves gain or, at power-up, only what that writes (POWER_UP_SEED: with SEED
// held), cut before operation cut; torn: that operation is left half done.
// False once it isn't reached.
enum { POWER_UP = -1, POWER_UP_SEED = -2, REFUSE_CALIBRATION = -3 };
enum Torn {
  TORN_NONE,
  TORN_START,
  TORN_END,
  // The calibration and the older half of the States are still readable.
  TORN_PREFIX,
  TORN_LAST
};

bool CutSave(const Bank& from, int gain, int cut, int torn) {
  static Bank before;
  static Bank after;
  uint32_t operations = 0;
  uint32_t erases[2];
  for (int done = 0; done < 2; ++done) {
    RestoreBank(from);
    const uint32_t start = test_writes + TestFlashErases();
    erases[done] = TestFlashErases();
    TestFlashBudget() = cut + done;
    Settings s;
    s.Init(gain == POWER_UP_SEED);
    if (gain >= 0) {
      s.mutable_state()->gain = uint8_t(gain);
      s.SaveState();
    } else if (gain == REFUSE_CALIBRATION) {
      SaveCalibration(&s, OutOfToleranceUnit());
    }
    TestFlashBudget() = -1;
    operations = test_writes + TestFlashErases() - start;
    erases[done] = TestFlashErases() - erases[done];
    TakeBank(done ? &after : &before);
  }
  if (operations <= uint32_t(cut)) {
    return false;
  }
  RestoreBank(before);
  if (torn == TORN_NONE || \
      (torn == TORN_PREFIX && erases[1] == erases[0])) {
    return true;
  }
  if (erases[1] == erases[0]) {
    // A word programmed.
    const uint32_t address = TestFlashProgrammed();
    if (torn == TORN_START) {
      TestFlashDamage(address);
    } else {
      const bool mirror = address < kSector;
      Poke(address, mirror
          ? &after.data.mirror[address - kMirror]
          : &after.data.sector[address - kSector], 16);
    }
    return true;
  }
  // A sector erased.
  for (int mirror = 0; mirror < 2; ++mirror) {
    const uint32_t base = mirror ? kMirror : kSector;
    const uint8_t* a = mirror ? before.data.mirror : before.data.sector;
    const uint8_t* b = mirror ? after.data.mirror : after.data.sector;
    if (!memcmp(a, b, kSectorSize)) {
      continue;
    }
    if (torn == TORN_PREFIX) {
      uint32_t used = kSectorSize;
      while (used > kCalibrationChunk && a[used - 1] == 255 &&
             !memcmp(a + used - 32, a + used - 31, 31)) {
        used -= 32;
      }
      const uint32_t kept = kCalibrationChunk +
          (used - kCalibrationChunk) / 64 * 32;
      Poke(base + kept, b + kept, kSectorSize - kept);
    } else {
      // Half of it erased, and a word between the two unreadable.
      const uint32_t half = kSectorSize / 2;
      const uint32_t erased = torn == TORN_START ? 0 : half;
      Poke(base + erased, b + erased, half);
      TestFlashDamage(base + (torn == TORN_START ? 0 : 96));
    }
  }
  return true;
}

int older_states;

bool HoldsState(const uint8_t* sector, const State& state) {
  for (uint32_t i = kCalibrationChunk; i < kSectorSize; i += kStateChunk) {
    if (!memcmp(sector + i, "STAT", 4) &&
        !memcmp(sector + i + 8, &state, sizeof(State))) {
      return true;
    }
  }
  return false;
}

// Every power cut of a save (or SEED) from a bank, then of the power-up after
// it: the calibration is intact, storage never locks, and the settings are
// the old or the new ones; or, once an erase left older ones readable, any
// saved earlier, or the defaults. loaded: those of each uncut power-up.
int CheckPowerCuts(
    const Bank& from,
    const PersistentData& unit,
    int gain,
    const State& new_state,
    const State& defaults,
    std::vector<State>* loaded) {
  static Bank cut_bank;
  int cuts = 0;
  RestoreBank(from);
  Settings before;
  CHECK(before.Init(false) && !before.write_locked());
  const State old_state = before.state();
  for (int torn = 0; torn < TORN_LAST; ++torn) {
    for (int cut = 0; CutSave(from, gain, cut, torn); ++cut) {
      TakeBank(&cut_bank);
      for (int boot_torn = 0; boot_torn < TORN_LAST; ++boot_torn) {
        int boot_cut = 0;
        bool more = true;
        do {
          more = CutSave(cut_bank, POWER_UP, boot_cut, boot_torn);
          if (!more && boot_torn) {
            break;  // Uncut: checked with the first shape.
          } else if (!more) {
            RestoreBank(cut_bank);
          }
          ++cuts;
          Settings s;
          bool ok = s.Init(false) && !s.write_locked() &&
              SameCalibration(s, unit);
          if (!SameState(s, old_state) && !SameState(s, new_state)) {
            ok = ok && (torn == TORN_PREFIX || boot_torn == TORN_PREFIX) &&
                (SameState(s, defaults) ||
                 HoldsState(from.data.sector, s.state()) ||
                 HoldsState(from.data.mirror, s.state()));
            ++older_states;
          }
          if (!more) {
            loaded->push_back(s.state());
          }
          // Saves go on, as stock reads them.
          s.mutable_state()->gain = 55;
          ok = ok && s.SaveState() && StockLoads(unit, s.state());
          if (!CHECK(ok)) {
            printf("  gain %d torn %d cut %d, power-up torn %d cut %d\n",
                gain, torn, cut, boot_torn, boot_cut);
          }
          ++boot_cut;
        } while (more);
      }
    }
  }
  RestoreBank(from);
  return cuts;
}

void FillStates(Settings* s) {
  while (s->chunk_storage_.next_state_chunk_index_ <= kStateChunks) {
    ++s->mutable_state()->gain;
    if (!CHECK(s->SaveState())) {
      return;
    }
  }
}

// A checksummed options chunk, in Drizzlet's 64-byte journal layout.
void PokeOptions(int slot) {
  uint8_t record[64];
  memset(record, 255, sizeof(record));
  memcpy(record, "DRZL", 4);
  record[4] = 56;
  record[5] = 0;
  record[8] = 1;
  record[40] = 0;
  Settings s;
  const uint16_t checksum = s.chunk_storage_.Checksum(record + 8, 56);
  memcpy(record + 6, &checksum, sizeof(checksum));
  Poke(kMirror + kCalibrationChunk + 64 * slot, record, sizeof(record));
}

PersistentData DrizzletMirror(PersistentData data) {
  memset(data.padding, 255, sizeof(data.padding));
  data.padding[60] = 2;  // Generation.
  data.padding[61] = data.padding[62] = data.padding[63] = 0;
  data.padding[64] = 0x4d;  // MB.
  data.padding[65] = 0x42;
  return data;
}

void TestDrizzletMirror() {
  test_checker.Start("TestDrizzletMirror");
  const PersistentData unit = OutOfToleranceUnit();
  for (int seed = 0; seed < 2; ++seed) {
    SetupUnit(unit, 0);
    PokeCalibration(kMirror, DrizzletMirror(unit));
    PokeOptions(0);
    PokeOptions(2);
    Take(&snapshot);
    Settings s;
    CHECK(s.Init(seed) && !s.write_locked());
    CHECK(SameCalibration(s, unit) && s.repair() == STORAGE_REPAIR_NONE);
    CHECK(StockLoads(unit, s.state()));
    CHECK(MirrorUnchanged(snapshot));
  }

  const PersistentData in_range = Calibration(0.05f);
  enum { SAVE, COMPACT, REFUSED, SEED, UNREADABLE, RECALIBRATE };
  for (int action = SAVE; action <= RECALIBRATE; ++action) {
    SetupUnit(in_range, 0);
    PokeCalibration(kMirror, DrizzletMirror(in_range));
    PokeOptions(0);
    PokeOptions(2);
    if (action == UNREADABLE) {
      TestFlashDamage(StateChunk(2));
    }
    Take(&snapshot);
    Settings s;
    CHECK(s.Init(action == SEED) && !s.write_locked());
    if (action == COMPACT) {
      FillStates(&s);
    }
    if (action <= COMPACT) {
      CHECK(s.SaveState());
    } else if (action == REFUSED) {
      CHECK(!SaveCalibration(&s, unit));
    } else if (action == RECALIBRATE) {
      CHECK(SaveCalibration(&s, Calibration(0.1f)));
    }
    const bool recalibrated = action == RECALIBRATE;
    CHECK(MirrorUnchanged(snapshot) ==
        !recalibrated);
    CHECK(StockLoads(recalibrated ? Calibration(0.1f) : in_range, s.state()));
  }
}

void TestDrizzletPadding() {
  test_checker.Start("TestDrizzletPadding");
  const PersistentData unit = OutOfToleranceUnit();
  enum { AS, CORRUPT, UNKNOWN, DIFFERENT, PARTIAL, RESERVED, OTHER_PRIMARY };
  for (int action = AS; action <= OTHER_PRIMARY; ++action) {
    SetupUnit(unit, 0);
    PersistentData mirror = DrizzletMirror(unit);
    if (action == AS) {
      mirror.padding[64] = 0x41;
      mirror.padding[65] = 0x53;
      PokeCalibration(kSector, mirror);
      mirror = unit;
    } else if (action == UNKNOWN) {
      mirror.padding[64] = 0x4e;
    } else if (action == DIFFERENT) {
      reinterpret_cast<uint8_t*>(mirror.adc_calibration)[0] ^= 1;
    } else if (action == PARTIAL) {
      memset(mirror.padding + 40, 255, 32);
    } else if (action == RESERVED) {
      mirror.padding[66] = 0;
    } else if (action == OTHER_PRIMARY) {
      PersistentData other = unit;
      other.padding[0] = 1;
      PokeCalibration(kSector, other);
    }
    PokeCalibration(kMirror, mirror);
    if (action == CORRUPT) {
      const uint8_t damaged = 0;
      Poke(kMirror + kCalibrationChunk - 1, &damaged, 1);
    }
    Take(&snapshot);
    Settings s;
    CHECK(s.Init(false));
    const bool locked = action >= UNKNOWN;
    CHECK(s.write_locked() == locked);
    CHECK(SameCalibration(s, locked ? Factory() : unit));
    CHECK(Unchanged(snapshot));
  }
}

void TestDrizzletUnmarkedMirror() {
  test_checker.Start("TestDrizzletUnmarkedMirror");
  const PersistentData unit = Calibration(0.05f);
  const State defaults = Defaults();
  for (int copy = 0; copy < 3; ++copy) {
    for (int primary = 0; primary < 3; ++primary) {
      const State saved = SetupMirroredState(unit, 0);
      PokeOptions(3);  // The journal need not start at the first free slot.
      if (copy == 1) {
        Poke(kMirror + kCalibrationChunk + 64 * 3, "SCPY", 4);
      }
      if (copy == 2) {
        PokeCalibration(kMirror, DrizzletMirror(unit));
      }
      if (!primary) {
        uint8_t state[kStateChunk];
        Peek(state, MirrorStateChunk(1), sizeof(state));
        Poke(StateChunk(1), state, sizeof(state));
      } else if (primary == 2) {
        uint8_t erased[kCalibrationChunk];
        memset(erased, 255, sizeof(erased));
        Poke(kSector, erased, sizeof(erased));
      }
      Take(&snapshot);
      Settings s;
      CHECK(s.Init(false) && !s.write_locked());
      CHECK(SameState(s, primary && copy == 2 ? defaults : saved));
      CHECK(MirrorUnchanged(snapshot));
      CHECK(s.SaveState() && MirrorUnchanged(snapshot));
    }
  }
}

void TestTuneupRebuildsMarkedMirror() {
  test_checker.Start("TestTuneupRebuildsMarkedMirror");
  const PersistentData unit = Calibration(0.05f);
  for (int primary = 0; primary < 2; ++primary) {
    SetupUnit(unit, 0);
    PersistentData marked = DrizzletMirror(unit);
    if (primary) {
      marked.padding[64] = 0x41;
      marked.padding[65] = 0x53;
    }
    PokeCalibration(kSector, marked);
    Settings s;
    CHECK(s.Init(false));
    s.mutable_state()->gain = 57;
    TestFlashBudget() = 7;  // Mirror erase, CALI, State, settings erase.
    CHECK(!s.chunk_storage_.RewriteSector(false, false));
    TestFlashBudget() = -1;
    CHECK(Flash::IsBlank(kSector, kSectorSize));
    Settings boot;
    CHECK(boot.Init(false) && SameCalibration(boot, unit));
    CHECK(boot.state().gain == 57 && StockLoads(unit, boot.state()));
    uint16_t slot;
    State copy;
    CHECK(!boot.chunk_storage_.ReadMirrorState(&copy, &slot));
  }
}

void TestDrizzletMirrorCuts() {
  test_checker.Start("TestDrizzletMirrorCuts");
  static Bank from;
  for (int out_of_range = 0; out_of_range < 2; ++out_of_range) {
    const PersistentData unit = out_of_range
        ? OutOfToleranceUnit() : Calibration(0.05f);
    const int actions[] = { 55, 66, REFUSE_CALIBRATION, POWER_UP_SEED, POWER_UP };
    for (unsigned i = 0; i < sizeof(actions) / sizeof(actions[0]); ++i) {
      SetupUnit(unit, 0);
      PokeCalibration(kMirror, DrizzletMirror(unit));
      PokeOptions(0);
      PokeOptions(1);
      if (i == 1) {
        Settings s;
        CHECK(s.Init(false));
        FillStates(&s);
      } else if (i == 4) {
        TestFlashDamage(StateChunk(2));
      }
      TakeBank(&from);
      for (int torn = TORN_NONE; torn <= TORN_LAST; ++torn) {
        for (int cut = 0; CutSave(from, actions[i], cut, torn); ++cut) {
          CHECK(MirrorUnchanged(from.data));
          Settings s;
          CHECK(s.Init(false) && !s.write_locked() && SameCalibration(s, unit));
          CHECK(MirrorUnchanged(from.data));
        }
      }
    }
  }
}

void TestOutOfRangeOnlyMirror() {
  test_checker.Start("TestOutOfRangeOnlyMirror");
  const PersistentData unit = OutOfToleranceUnit();
  for (int marked = 0; marked < 2; ++marked) {
    SetupUnit(unit, 0);
    PokeCalibration(kMirror, marked ? DrizzletMirror(unit) : unit);
    Settings before;
    CHECK(before.Init(false) && !before.write_locked());
    HAL_FLASH_Unlock();
    CHECK(before.chunk_storage_.EraseSector(15, kSector));
    HAL_FLASH_Lock();
    Settings s;
    CHECK(s.Init(false) && !s.write_locked() && SameCalibration(s, unit));
    CHECK(StockLoads(unit, s.state()));
  }
}

void TestStockBootAfterTuneupErase() {
  test_checker.Start("TestStockBootAfterTuneupErase");
  const PersistentData unit = OutOfToleranceUnit();
  const PersistentData factory = Factory();
  const State defaults = Defaults();
  static Bank from;
  for (int marked = 0; marked < 2; ++marked) {
    SetupUnit(unit, 0);
    PokeCalibration(kMirror, marked ? DrizzletMirror(unit) : unit);
    if (marked) {
      PokeOptions(0);
    }
    Settings running;
    CHECK(running.Init(false));
    if (!CHECK(!running.write_locked())) {
      continue;
    }
    FillStates(&running);
    TakeBank(&from);
    int stock_resets = 0;
    for (int cut = 0; CutSave(from, 57, cut, TORN_NONE); ++cut) {
      if (!Flash::IsBlank(kSector, kSectorSize)) {
        continue;
      }
      ++stock_resets;
      PersistentData calibration = factory;
      State state = defaults;
      stmlib::ChunkStorage<15, PersistentData, State> stock;
      const int wide_sectors = TestFlash().wide_sectors;
      CHECK(!stock.Init(&calibration, &state));
      // The stock library passes the absolute sector number to the HAL.
      CHECK(TestFlash().wide_sectors == wide_sectors + 1);
      TestFlash().wide_sectors = wide_sectors;
      CHECK(StockLoads(factory, defaults));
      Settings tuned;
      CHECK(tuned.Init(false) && !tuned.write_locked());
      Take(&snapshot);
      for (int save = 0; save < 2; ++save) {
        tuned.chunk_storage_.next_state_chunk_index_ = kStateChunks + 1;
        tuned.mutable_state()->gain = uint8_t(58 + save);
        CHECK(tuned.SaveState() && StockLoads(factory, tuned.state()));
        PersistentData mirror;
        CHECK(tuned.chunk_storage_.ReadMirror(&mirror) &&
            mirror.SameCalibration(unit));
        if (marked) {
          CHECK(MirrorUnchanged(snapshot));
        } else {
          uint16_t slot;
          State copy;
          CHECK(!tuned.chunk_storage_.ReadMirrorState(&copy, &slot));
        }
      }
    }
    CHECK(stock_resets == 1);
  }

  SetupUnit(unit, 0);
  PokeCalibration(kMirror, DensityOffset(0.5f));
  Settings repair;
  CHECK(repair.Init(true) && !repair.write_locked());
  CHECK(repair.repair() == STORAGE_REPAIR_CALIBRATION_RESET);
  CHECK(StockLoads(factory, defaults) && MirrorHolds(factory));
  Settings reboot;
  CHECK(reboot.Init(false) && SameCalibration(reboot, factory));
}

void ClearMirror() {
  static uint8_t blank[kSectorSize];
  memset(blank, 255, sizeof(blank));
  Poke(kMirror, blank, sizeof(blank));
}

void TestFactoryPrimaryCopiesState() {
  test_checker.Start("TestFactoryPrimaryCopiesState");
  const PersistentData unit = OutOfToleranceUnit();
  Setup(Factory(), kStateChunks - 1);
  ClearMirror();
  PokeCalibration(kMirror, unit);
  Settings running;
  CHECK(running.Init(false) && !running.write_locked());
  CHECK(running.chunk_storage_.next_state_chunk_index_ == kStateChunks + 1);
  running.mutable_state()->gain = 17;
  HAL_FLASH_Unlock();
  CHECK(running.chunk_storage_.WriteChunk(
      MirrorStateChunk(1), &running.state()));
  HAL_FLASH_Lock();

  running.mutable_state()->gain = 57;
  const uint32_t erases = TestFlashErases();
  TestFlashBudget() = 2;  // State copy, then settings erase.
  CHECK(!running.SaveState());
  TestFlashBudget() = -1;
  CHECK(TestFlashErases() == erases + 1);
  CHECK(Flash::IsBlank(kSector, kSectorSize));
  Settings boot;
  CHECK(boot.Init(false) && !boot.write_locked());
  CHECK(boot.state().gain == 57);
  PersistentData mirror;
  CHECK(boot.chunk_storage_.ReadMirror(&mirror) && mirror.SameCalibration(unit));
}

void TestFactoryPrimaryPowerCuts() {
  test_checker.Start("TestFactoryPrimaryPowerCuts");
  const PersistentData unit = OutOfToleranceUnit();
  static Bank from;
  for (int layout = 0; layout < 4; ++layout) {
    const bool foreign = layout >= 2;
    Setup(Factory(), kStateChunks - 1);
    ClearMirror();
    PokeCalibration(kMirror, layout == 2 ? DrizzletMirror(unit) : unit);
    if (layout == 1) {
      for (int slot = 1; slot <= kStateChunks; ++slot) {
        Poke(MirrorStateChunk(slot), "used", 4);
      }
    } else if (foreign) {
      PokeOptions(0);
    }
    TakeBank(&from);
    int erased = 0;
    for (int torn = TORN_NONE; torn <= TORN_LAST; ++torn) {
      for (int cut = 0; CutSave(from, 57, cut, torn); ++cut) {
        const bool blank = Flash::IsBlank(kSector, kSectorSize);
        Settings boot;
        CHECK(boot.Init(false) && !boot.write_locked());
        PersistentData mirror;
        CHECK(boot.chunk_storage_.ReadMirror(&mirror) &&
            mirror.SameCalibration(unit));
        if (foreign || layout == 1) {
          CHECK(MirrorUnchanged(from.data));
        }
        if (blank && torn == TORN_NONE) {
          ++erased;
          CHECK(SameCalibration(boot, unit));
          if (layout == 0) {
            CHECK(boot.state().gain == 57);
          }
        }
      }
    }
    CHECK(erased > 0);
  }
}

void TestTuneupCopyAfterOptions() {
  test_checker.Start("TestTuneupCopyAfterOptions");
  const PersistentData unit = Calibration(0.05f);
  for (int primary = 0; primary < 2; ++primary) {
    SetupUnit(unit, 0);
    PokeCalibration(kMirror, unit);
    PokeOptions(0);
    Settings s;
    CHECK(s.Init(false));
    s.mutable_state()->gain = 57;
    const State saved = s.state();
    // The old Tuneup appends a STAT after a matching unmarked mirror's DRZL.
    uint16_t slot;
    State prior;
    CHECK(!s.chunk_storage_.ReadMirrorState(&prior, &slot) && slot == 3);
    HAL_FLASH_Unlock();
    CHECK(s.chunk_storage_.WriteChunk(MirrorStateChunk(slot), &saved));
    CHECK(s.chunk_storage_.EraseSector(15, kSector));
    if (primary) {
      CHECK(s.chunk_storage_.WriteChunk(kSector, &unit));
    }
    HAL_FLASH_Lock();
    Take(&snapshot);
    Settings boot;
    CHECK(boot.Init(false) && !boot.write_locked());
    CHECK(SameCalibration(boot, unit) && SameState(boot, saved));
    CHECK(MirrorUnchanged(snapshot));
  }
}

void CheckUnitPowerCuts(
    const PersistentData& unit, std::vector<State>* loaded) {
  const bool in_range = Settings::CalibrationPlausible(unit, Factory());
  const State defaults = Defaults();
  static Bank from;
  // Stock's padding, a Drizzlet's, and one that leaves words at all ones.
  const int paddings[] = { 0, 0x5a, 0xff };
  for (int i = 0; i < 3; ++i) {
    const int padding = paddings[i];
    SetupUnit(unit, padding);
    if (!padding && !in_range) {
      // The header read back from the unit.
      const uint8_t header[8] = { 'C', 'A', 'L', 'I', 120, 0, 0x76, 0xe8 };
      uint8_t written[8];
      Peek(written, kSector, sizeof(written));
      CHECK(!memcmp(written, header, sizeof(header)));
    }
    // Its first and second saves, then compactions without and with a
    // mirror; SEED held at power-up from each, too.
    for (int save = 0; save < 4; ++save) {
      if (save) {
        Settings s;
        CHECK(s.Init(false));
        s.mutable_state()->gain = uint8_t(save);
        CHECK(s.SaveState());
        if (save > 1) {
          FillStates(&s);
        }
      }
      TakeBank(&from);
      Settings before;
      CHECK(before.Init(false));
      State new_state = before.state();
      new_state.gain = uint8_t(100 + save);
      CHECK(CheckPowerCuts(
          from, unit, new_state.gain, new_state, defaults, loaded) > 3);
      CHECK(CheckPowerCuts(
          from, unit, POWER_UP_SEED, defaults, defaults, loaded) > 20);
    }
    // SEED with the only State in the mirror, or beside a torn mirror.
    for (int torn = 0; torn < 2; ++torn) {
      SetupMirroredState(unit, padding);
      uint8_t chunk[kCalibrationChunk];
      Peek(chunk, kMirror, sizeof(chunk));
      Poke(kSector, chunk, sizeof(chunk));
      if (torn) {
        Setup(unit, 5);
        TestFlashDamage(kMirror + 64);
      }
      TakeBank(&from);
      CHECK(CheckPowerCuts(
          from, unit, POWER_UP_SEED, defaults, defaults, loaded) > 20);
    }
  }
}

// One out of range fares as one in range.
void TestOutOfRangePowerCuts() {
  test_checker.Start("TestOutOfRangePowerCuts");
  std::vector<State> out_of_range;
  std::vector<State> in_range;
  older_states = 0;
  CheckUnitPowerCuts(OutOfToleranceUnit(), &out_of_range);
  CHECK(older_states > 0);
  older_states = 0;
  CheckUnitPowerCuts(Calibration(0.05f), &in_range);
  CHECK(older_states > 0);
  CHECK(in_range.size() > 100 && out_of_range.size() == in_range.size());
  CHECK(!memcmp(&out_of_range[0], &in_range[0],
      std::min(out_of_range.size(), in_range.size()) * sizeof(State)));
}

// A recalibration that fails or is refused leaves the whole stored record in
// RAM: the next compaction keeps its mirror, and no cut of it locks storage.
void TestFailedRecalibrationKeepsRecord() {
  test_checker.Start("TestFailedRecalibrationKeepsRecord");
  static Bank from;
  for (int i = 0; i < 6; ++i) {
    const int failure = i % 3;
    const PersistentData unit = i < 3
        ? OutOfToleranceUnit()
        : Calibration(0.05f);
    int steps = -1;
    for (int cut = -1; cut <= steps; ++cut) {
      if (cut < 0) {
        SetupMirroredState(unit, 0x5a);
        uint8_t chunk[kCalibrationChunk];
        Peek(chunk, kMirror, sizeof(chunk));
        Poke(kSector, chunk, sizeof(chunk));
        Settings first;
        CHECK(first.Init(false) && first.SaveState());
        TakeBank(&from);
      }
      RestoreBank(from);
      Settings s;
      CHECK(s.Init(false) && !s.write_locked());
      const PersistentData record = s.persistent_data();
      CHECK(record.padding[0] == 0x5a);
      if (failure == 0) {
        TestFlash().supply_low = true;
      } else if (failure == 1) {
        TestFlashFailures() = kFlashAttempts;
      }
      CHECK(!SaveCalibration(
          &s, failure == 2 ? DensityOffset(0.749f) : Calibration(0.1f)));
      TestFlash().supply_low = false;
      TestFlashFailures() = 0;
      CHECK(!memcmp(&s.persistent_data(), &record, sizeof(record)));
      // The refused save left the next one to rewrite the sector; a failed
      // mirror leaves it taking States until it is full.
      if (failure) {
        FillStates(&s);
      }
      const uint32_t erases = TestFlashErases();
      const uint32_t operations = test_writes + erases;
      s.mutable_state()->gain = 99;
      TestFlashBudget() = cut;
      const bool saved = s.SaveState();
      TestFlashBudget() = -1;
      if (cut < 0) {
        steps = int(test_writes + TestFlashErases() - operations);
        CHECK(saved && TestFlashErases() == erases + 1);
      }
      Settings loaded;
      if (!CHECK(loaded.Init(false) && !loaded.write_locked() &&
          SameCalibration(loaded, unit))) {
        printf("  case %d cut %d\n", i, cut);
      }
    }
    CHECK(steps > 5);
  }
}

// One cut in the first write of a mirror, beside a calibration out of range,
// leaves an unreadable word in it: the module still boots unlocked.
void TestFirstMirrorWriteCut() {
  test_checker.Start("TestFirstMirrorWriteCut");
  const PersistentData unit = OutOfToleranceUnit();
  static Bank from;
  SetupUnit(unit, 0);
  {
    Settings s;
    CHECK(s.Init(false) && s.SaveState());
    FillStates(&s);
  }
  TakeBank(&from);
  Settings before;
  CHECK(before.Init(false));
  const State saved = before.state();
  // The erase, then the record's words.
  for (int word = 0; word < 4; ++word) {
    CHECK(CutSave(from, 99, 1 + word, TORN_START));
    Settings s;
    PersistentData mirror;
    CHECK(s.chunk_storage_.ReadChunk(kMirror, &mirror) ==
        s.chunk_storage_.CHUNK_UNREADABLE);
    CHECK(s.Init(false) && !s.write_locked());
    CHECK(SameCalibration(s, unit) && SameState(s, saved));
    CHECK(s.SaveState() && MirrorHolds(unit));
  }
}

// With the sector's calibration lost, its own readable State still wins over
// the mirror's, out of range as in range.
void TestLostCalibrationKeepsSectorState() {
  test_checker.Start("TestLostCalibrationKeepsSectorState");
  for (int in_range = 0; in_range < 2; ++in_range) {
    const PersistentData unit = in_range
        ? Calibration(0.05f)
        : OutOfToleranceUnit();
    uint8_t states[2][kStateChunk];
    for (int i = 0; i < 2; ++i) {
      Setup(unit, 0);
      Settings s;
      CHECK(s.Init(false));
      s.mutable_state()->gain = uint8_t(10 * (i + 1));
      CHECK(s.SaveState());
      Peek(states[i], StateChunk(2), kStateChunk);
    }
    SetupMirroredState(unit, 0);
    Poke(StateChunk(1), states[0], kStateChunk);
    Poke(MirrorStateChunk(1), states[1], kStateChunk);
    TestFlashDamage(kSector + 64);
    Settings s;
    CHECK(s.Init(false) && !s.write_locked() && SameCalibration(s, unit));
    CHECK(s.state().gain == 10 && StockLoads(unit, s.state()));
    Settings again;
    CHECK(again.Init(false) && again.state().gain == 10);
  }
}

// A State copy in the mirror that no cleared word retires, whether or not the
// calibration before it is valid.
bool LiveCopy() {
  Settings s;
  State copy;
  uint16_t slot;
  return s.chunk_storage_.ReadMirrorState(&copy, &slot);
}

// The same States in both sectors, beside either calibration: primary States,
// then the word that ends them; a mirror with free slots left, whose last used
// ones are a live copy, a torn one over it, or a retired one.
enum { END_BLANK, END_UNREADABLE, END_INVALID, END_LAST };
enum { COPY_LIVE, COPY_TORN, COPY_RETIRED, COPY_LAST };
enum { RECORD_SAME, RECORD_TORN, RECORD_INVALID, RECORD_LAST };

struct RetirementLayout {
  int states;
  int end;
  int free;
  int copy;
  int mirror;
};

void SetupRetirement(const PersistentData& unit, const RetirementLayout& l) {
  static uint8_t slots[kSectorSize - kCalibrationChunk];
  uint8_t chunks[8][kStateChunk];
  Setup(unit, 0);
  {
    Settings s;
    s.Init(false);
    for (int i = 0; i < 8; ++i) {
      s.mutable_state()->gain = uint8_t(10 * (i + 1));
      s.SaveState();
      Peek(chunks[i], StateChunk(2 + i), kStateChunk);
    }
  }
  memset(slots, 255, sizeof(slots));
  for (int i = 0; i < l.states; ++i) {
    memcpy(&slots[i * kStateChunk], chunks[i], kStateChunk);
  }
  if (l.end == END_INVALID) {
    memset(&slots[l.states * kStateChunk], 0x3c, kStateChunk);
  }
  Poke(StateChunk(1), slots, sizeof(slots));
  if (l.end == END_UNREADABLE) {
    TestFlashDamage(StateChunk(l.states + 1));
  }

  PokeCalibration(kMirror, unit);
  memset(slots, 255, sizeof(slots));
  const int used = kStateChunks - l.free;
  memset(slots, 0, used * kStateChunk);
  memcpy(&slots[(used - 2) * kStateChunk], chunks[7], kStateChunk);
  if (l.copy == COPY_LIVE) {
    memcpy(&slots[(used - 1) * kStateChunk], chunks[7], kStateChunk);
  }
  Poke(MirrorStateChunk(1), slots, sizeof(slots));
  if (l.copy == COPY_TORN) {
    TestFlashDamage(MirrorStateChunk(used));
  }
  if (l.mirror == RECORD_TORN) {
    TestFlashDamage(kMirror + 64);
  } else if (l.mirror == RECORD_INVALID) {
    const uint8_t zeros[32] = { 0 };
    Poke(kMirror, zeros, sizeof(zeros));
  }
}

// What becomes of a mirrored State doesn't depend on the calibration's range;
// out of it, the sector's erase waits for the next save. So does the mirror's
// where its calibration is invalid: until then its State is ignored.
bool SameRetirement(const RetirementLayout& l) {
  const bool mirror_erase_waits = l.mirror != RECORD_SAME &&
      (l.end == END_UNREADABLE || !l.states);
  bool live[2][2];
  State loaded[2][2];
  bool ok = true;
  for (int in_range = 0; in_range < 2; ++in_range) {
    const PersistentData unit = in_range
        ? Calibration(0.05f)
        : OutOfToleranceUnit();
    SetupRetirement(unit, l);
    const bool live_before = LiveCopy();
    const uint32_t erases = TestFlashErases();
    Settings s;
    ok = ok && s.Init(false) && !s.write_locked() && SameCalibration(s, unit);
    ok = ok && (in_range || TestFlashErases() == erases);
    loaded[in_range][0] = s.state();
    live[in_range][0] = LiveCopy();
    if (mirror_erase_waits) {
      const bool kept = live_before && (l.free < 3 || !l.states);
      ok = ok && live[in_range][0] == (!in_range && kept);
      live[in_range][0] = false;
      for (int i = 0; i < 3 && !in_range; ++i) {
        Settings again;
        ok = ok && again.Init(false) && SameState(again, loaded[0][0]);
        ok = ok && again.state().gain != 80 && LiveCopy() == kept;
      }
    } else if (!l.states && l.mirror == RECORD_SAME) {
      // The only State is the mirror's, until the sector is rewritten.
      ok = ok && (in_range || live[0][0] == live_before);
      live[in_range][0] = false;
    }
    s.mutable_state()->gain = 99;
    ok = ok && s.SaveState();
    live[in_range][1] = LiveCopy();
    ok = ok && !(mirror_erase_waits && live[in_range][1]);
    Settings again;
    ok = ok && again.Init(false) && SameCalibration(again, unit);
    loaded[in_range][1] = again.state();
  }
  return ok && !memcmp(live[0], live[1], sizeof(live[0])) &&
      !memcmp(loaded[0], loaded[1], sizeof(loaded[0]));
}

void TestRetirementMatchesInRange() {
  test_checker.Start("TestRetirementMatchesInRange");
  // One free slot isn't enough for the rewrite's copy: the live one stays.
  for (int mirror = 0; mirror < RECORD_LAST; ++mirror) {
    for (int free = 0; free < 5; ++free) {
      const RetirementLayout l = {
        3, END_UNREADABLE, free, COPY_LIVE, mirror
      };
      SetupRetirement(OutOfToleranceUnit(), l);
      Settings s;
      CHECK(s.Init(false) && s.state().gain == 30);
      CHECK(LiveCopy() == (free < 3));
      CHECK(SameRetirement(l));
    }
  }
  uint32_t random = 1;
  for (int i = 0; i < 400; ++i) {
    int draw[5];
    const int ranges[] = { 8, END_LAST, 8, COPY_LAST, RECORD_LAST };
    for (int j = 0; j < 5; ++j) {
      random = random * 1664525 + 1013904223;
      draw[j] = int((random >> 16) % ranges[j]);
    }
    const RetirementLayout l = {
      draw[0], draw[1], draw[2] < 6 ? draw[2] : 40 * draw[2], draw[3], draw[4]
    };
    if (!CHECK(SameRetirement(l))) {
      printf("  states %d end %d free %d copy %d mirror %d\n",
          l.states, l.end, l.free, l.copy, l.mirror);
    }
  }
}

// A damaged mirror that an interrupted erase turns into a valid record again.
void TestMirrorMadeValidByErase() {
  test_checker.Start("TestMirrorMadeValidByErase");
  const PersistentData unit = OutOfToleranceUnit();
  uint8_t blank[32];
  memset(blank, 255, sizeof(blank));

  // Drizzlet RC2's, in range, beside a newer calibration out of range: its
  // trailer leaves the record's third word at 0xff. RC2's replaces the newer
  // one, as it does when it was never damaged.
  PersistentData rc2 = Calibration(0.1f);
  memset(rc2.padding, 255, sizeof(rc2.padding));
  rc2.padding[56] = 1;
  for (int damaged = 0; damaged < 2; ++damaged) {
    SetupUnit(unit, 0);
    PokeCalibration(kMirror, rc2);
    if (damaged) {
      TestFlashDamage(kMirror + 64);
      const uint32_t erases = TestFlashErases();
      Settings s;
      CHECK(s.Init(false) && !s.write_locked() && SameCalibration(s, unit));
      CHECK(TestFlashErases() == erases);
      TestFlashRepairAll();
      Poke(kMirror + 64, blank, sizeof(blank));
    }
    Settings s;
    CHECK(s.Init(false) && !s.write_locked() && SameCalibration(s, rc2));
    CHECK(StockLoads(rc2, s.state()));
    // A recalibration in range replaces it; one out of range is refused.
    CHECK(!SaveCalibration(&s, unit) && SameCalibration(s, rc2));
    CHECK(SaveCalibration(&s, Calibration(0.05f)));
    Settings again;
    CHECK(again.Init(false) && SameCalibration(again, Calibration(0.05f)));
  }

  // One out of range (no release leaves it): storage locks, as beside any
  // other record, with the calibration kept and nothing written.
  SetupUnit(unit, 0);
  PersistentData other = unit;
  memset(&other.padding[40], 255, 32);
  PokeCalibration(kMirror, other);
  const uint8_t zeros[32] = { 0 };
  Poke(kMirror + 96, zeros, sizeof(zeros));
  Settings unlocked;
  CHECK(unlocked.Init(false) && !unlocked.write_locked());
  Poke(kMirror + 96, blank, sizeof(blank));
  Take(&snapshot);
  Settings s;
  CHECK(s.Init(false) && s.write_locked());
  s.mutable_state()->gain = 55;
  CHECK(!s.SaveState() && !SaveCalibration(&s, Calibration(0.1f)));
  CHECK(Unchanged(snapshot) && StockLoads(unit, unlocked.state()));
}

// An older calibration in range, its third word all ones, as a November
// release restores Drizzlet RC2's copy.
PersistentData RestoredRecord() {
  PersistentData data = Calibration(0.1f);
  memset(data.padding, 255, sizeof(data.padding));
  data.padding[56] = 1;
  return data;
}

// The same in the settings sector, damaged, beside a newer calibration in the
// mirror: the restore brings back the newer one, but if its erase is cut once
// the damage is cleared, the older one reads again and replaces it.
void TestSectorMadeValidByErase() {
  test_checker.Start("TestSectorMadeValidByErase");
  const PersistentData newer = OutOfToleranceUnit();
  const PersistentData older = RestoredRecord();
  for (int cleared = 0; cleared < 2; ++cleared) {
    SetupUnit(newer, 0);
    PokeCalibration(kSector, older);
    PokeCalibration(kMirror, newer);
    if (cleared) {
      uint8_t blank[32];
      memset(blank, 255, sizeof(blank));
      Poke(kSector + 64, blank, sizeof(blank));
    } else {
      TestFlashDamage(kSector + 64);
    }
    const PersistentData& expected = cleared ? older : newer;
    Settings s;
    CHECK(s.Init(false) && !s.write_locked());
    CHECK(SameCalibration(s, expected));
    FillStates(&s);
    CHECK(s.SaveState() && MirrorHolds(expected));
    CHECK(StockLoads(expected, s.state()));
  }
}

// From flash with no damage, no single cut of a save, of SEED or of a
// power-up changes which calibration loads.
void TestOneCutKeepsSelection() {
  test_checker.Start("TestOneCutKeepsSelection");
  const PersistentData unit = OutOfToleranceUnit();
  const PersistentData older = RestoredRecord();
  PersistentData padded = unit;
  memset(padded.padding, 255, sizeof(padded.padding));
  // The sector's, the mirror's (NULL: blank), and the one that loads.
  const PersistentData* layouts[][3] = {
    { &unit, NULL, &unit },
    { &padded, &padded, &unit },
    { &older, &older, &older },
    { &unit, &older, &older },
    { &older, &unit, &older },
  };
  const int gains[] = { 99, POWER_UP, POWER_UP_SEED };
  static Bank from;
  for (size_t i = 0; i < sizeof(layouts) / sizeof(layouts[0]); ++i) {
    // A full sector: the next save rewrites it.
    SetupUnit(unit, 0);
    {
      Settings s;
      CHECK(s.Init(false) && s.SaveState());
      FillStates(&s);
    }
    PokeCalibration(kSector, *layouts[i][0]);
    if (layouts[i][1]) {
      PokeCalibration(kMirror, *layouts[i][1]);
    }
    TakeBank(&from);
    int cuts = 0;
    for (int j = 0; j < 3; ++j) {
      for (int torn = 0; torn < TORN_LAST; ++torn) {
        for (int cut = 0; CutSave(from, gains[j], cut, torn); ++cut) {
          ++cuts;
          Settings s;
          if (!CHECK(s.Init(false) && !s.write_locked() &&
              SameCalibration(s, *layouts[i][2]))) {
            printf("  layout %d gain %d torn %d cut %d\n",
                int(i), gains[j], torn, cut);
          }
        }
      }
    }
    CHECK(cuts > 20);
  }
}

// A settings sector that never programs is erased once per power-up, in
// range or out of it (#533).
void TestUnprogrammableSectorErases() {
  test_checker.Start("TestUnprogrammableSectorErases");
  for (int in_range = 0; in_range < 2; ++in_range) {
    const PersistentData unit = in_range
        ? Calibration(0.05f)
        : OutOfToleranceUnit();
    SetupMirroredState(unit, 0);
    TestFlashDamage(kSector + 64);
    for (int boot = 0; boot < 3; ++boot) {
      const uint32_t erases = TestFlashErases();
      TestFlashStuckWord() = kSector;
      Settings s;
      CHECK(s.Init(false) && !s.write_locked() && SameCalibration(s, unit));
      TestFlashStuckWord() = 0;
      CHECK(TestFlashErases() == erases + 1);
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
    TestFlash().supply_low = true;  // The restore is refused.
    Settings s;
    CHECK(s.Init(false));
    TestFlash().supply_low = false;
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
    TestFlash().supply_low = true;  // The restore is refused.
    CHECK(s.Init(false));
    TestFlash().supply_low = false;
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

// A new calibration's save keeps the copy power-up chose in the sector
// until the mirror holds the new one: no cut brings back the other.
void TestSelectedCalibrationKept() {
  test_checker.Start("TestSelectedCalibrationKept");
  // Factory values in the sector beat a mirror out of range, at power-up
  // and through any cut of a new calibration's save.
  {
    Defaults();
    uint8_t factory_chunk[kCalibrationChunk];
    Peek(factory_chunk, kSector, sizeof(factory_chunk));
    for (int cut = 0; cut <= 12; ++cut) {
      Setup(OutOfToleranceUnit(), 5);
      Poke(kSector, factory_chunk, sizeof(factory_chunk));
      Settings s;
      CHECK(s.Init(false) && SameCalibration(s, Factory()));
      memcpy(s.mutable_persistent_data()->adc_calibration,
          Calibration(-0.1f).adc_calibration,
          sizeof(Calibration(-0.1f).adc_calibration));
      TestFlashBudget() = cut;
      s.SavePersistentData();
      TestFlashBudget() = -1;
      Settings loaded;
      CHECK(loaded.Init(false));
      if (!CHECK(!loaded.write_locked() &&
              (SameCalibration(loaded, Factory()) ||
                  SameCalibration(loaded, Calibration(-0.1f))))) {
        printf("  cut %d\n", cut);
      }
    }
  }
  const PersistentData selected = Calibration(0.1f);
  const PersistentData new_calibration = Calibration(-0.1f);
  const PersistentData wild = DensityOffset(0.5f);
  for (int cut = 0; cut <= 17; ++cut) {
    Setup(wild, 1);
    uint8_t chunk[kCalibrationChunk];
    Peek(chunk, kSector, sizeof(chunk));
    Setup(selected, 5);
    Poke(kSector, chunk, sizeof(chunk));
    Settings s;
    TestFlash().supply_low = true;  // The restore is refused.
    CHECK(s.Init(false));
    TestFlash().supply_low = false;
    CHECK(SameCalibration(s, selected));
    memcpy(s.mutable_persistent_data()->adc_calibration,
        new_calibration.adc_calibration,
        sizeof(new_calibration.adc_calibration));
    TestFlashBudget() = cut;
    s.SavePersistentData();
    TestFlashBudget() = -1;

    Settings loaded;
    CHECK(loaded.Init(false) && !loaded.write_locked());
    if (!CHECK(SameCalibration(
        loaded, cut <= 11 ? selected : new_calibration))) {
      printf("  cut %d\n", cut);
    }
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
  bool foreign;
  CHECK(!s.chunk_storage_.MirrorPersistentData(&foreign, false));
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
  // A mirror write refused for a low supply leaves the settings sector
  // alone; the save is held in RAM, retried at the next save, and nothing
  // locks.
  const PersistentData recalibrated = Calibration(-0.05f);
  memcpy(s.mutable_persistent_data()->adc_calibration,
      recalibrated.adc_calibration, sizeof(recalibrated.adc_calibration));
  Take(&snapshot);
  TestFlash().supply_low = true;
  s.SavePersistentData();
  TestFlash().supply_low = false;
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

// The next power-up, then a save of these records.
void SaveAfterPowerUp(const Records& r) {
  Records loaded;
  Storage storage;
  storage.Init(&loaded.calibration, &loaded.state);
  loaded = r;
  storage.SaveState();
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
    // The settings stay in RAM, and the first save after the next power-up
    // rewrites the sector.
    const uint32_t erases = TestFlashErases();
    storage.SaveState();
    CHECK(TestFlashErases() == erases && Loads(old));
    SaveAfterPowerUp(r);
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
      // Refused every time: the previous record still loads, and the first
      // save after the next power-up goes in the free slot.
      CHECK(Loads(old));
      SaveAfterPowerUp(r);
      CHECK(TestFlashOverwrites() == overwrites);
      CHECK(StateRecords() == records + 1);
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

// How a sector fails: each erase, or the first word of its rewrite.
enum { BAD_WORD = BAD_ERASE_LAST, BAD_LAST };

void SetBad(uint32_t sector, int how) {
  TestFlash().bad_sector = how == BAD_WORD ? 0 : sector;
  TestFlash().bad_erase = how;
  TestFlashStuckWord() = how == BAD_WORD ? sector : 0;
}

void SetGood() {
  SetBad(0, BAD_ERASE_REFUSED);
}

void ClearSectorErases() {
  std::fill(&TestFlash().sector_erases[0], &TestFlash().sector_erases[8], 0);
}

int SectorErases(uint32_t sector) {
  return TestFlash().sector_erases[(sector >> 17) & 7];
}

// The mirror's record torn: the next rewrite writes it again first.
void TearMirror() {
  uint8_t torn[kStateChunk];
  memset(torn, 0, sizeof(torn));
  Poke(kMirror, torn, sizeof(torn));
}

// A module whose next save rewrites the settings sector.
void SetupFull(const PersistentData& calibration, bool torn_mirror) {
  Setup(calibration, 5);
  {
    Settings s;
    CHECK(s.Init(false));
    FillStates(&s);
  }
  if (torn_mirror) {
    TearMirror();
  }
}

// #533: a sector whose erase or rewrite fails isn't erased again until the next
// power-up, and the save works again if the sector does.
void TestFailedRewriteWaitsForPowerUp() {
  test_checker.Start("TestFailedRewriteWaitsForPowerUp");
  const PersistentData calibration = Calibration(0.1f);
  for (int i = 0; i < 2 * BAD_LAST; ++i) {
    const uint32_t sector = i & 1 ? kMirror : kSector;
    const int how = i / 2;
    SetupFull(calibration, i & 1);
    Settings s;
    CHECK(s.Init(false));
    SetBad(sector, how);
    ClearSectorErases();
    s.mutable_state()->gain = 99;
    CHECK(!s.SaveState());
    const int tries = how == BAD_WORD ? 1 : kFlashAttempts;
    CHECK(SectorErases(sector) == tries);
    for (int j = 0; j < 20; ++j) {
      s.mutable_state()->media = j & 3;
      CHECK(!s.SaveState());
      CHECK(!SaveCalibration(&s, Calibration(-0.05f)));
    }
    if (!CHECK(SectorErases(sector) == tries &&
        SectorErases(kSector) + SectorErases(kMirror) == tries)) {
      printf("  case %d: %d erases\n", i, SectorErases(sector));
    }
    // In use in RAM; the calibration is the one the next power-up loads.
    CHECK(s.state().gain == 99 && s.state().media == 3);
    CHECK(!s.write_locked() && !s.supply_refused());
    CHECK(SameCalibration(s, calibration));
    SetGood();
    Settings boot;
    CHECK(boot.Init(false) && !boot.write_locked());
    CHECK(SameCalibration(boot, calibration));
    boot.mutable_state()->gain = 98;
    CHECK(boot.SaveState());
    Settings loaded;
    CHECK(loaded.Init(false) && SameState(loaded, boot.state()));
    CHECK(StockLoads(calibration, boot.state()));
  }
}

void TestFailedSectorKeepsDrizzletMirror() {
  test_checker.Start("TestFailedSectorKeepsDrizzletMirror");
  const PersistentData unit = Calibration(0.05f);
  SetupUnit(unit, 0);
  PokeCalibration(kMirror, DrizzletMirror(unit));
  PokeOptions(0);
  TestFlashDamage(StateChunk(2));
  SetBad(kSector, BAD_ERASE_REFUSED);
  ClearSectorErases();
  Take(&snapshot);
  Settings s;
  CHECK(s.Init(false) && SameCalibration(s, unit));
  CHECK(s.chunk_storage_.sector_failed_);
  CHECK(SectorErases(kSector) == kFlashAttempts);
  CHECK(!s.SaveState() && !SaveCalibration(&s, Calibration(0.1f)));
  CHECK(SectorErases(kSector) == kFlashAttempts);
  CHECK(SectorErases(kMirror) == 0 && MirrorUnchanged(snapshot));
  SetGood();
  Settings boot;
  CHECK(boot.Init(false) && SameCalibration(boot, unit));
  CHECK(boot.SaveState() && MirrorUnchanged(snapshot));
}

// A recalibration the mirror can't take leaves the settings sector saving
// settings; it is rewritten when full only if the mirror still holds its
// calibration.
void TestFailedMirrorKeepsSavingStates() {
  test_checker.Start("TestFailedMirrorKeepsSavingStates");
  const PersistentData calibration = Calibration(0.1f);
  for (int how = 0; how < BAD_LAST; ++how) {
    Setup(calibration, 5);
    Settings s;
    CHECK(s.Init(false));
    const uint16_t next = s.chunk_storage_.next_state_chunk_index_;
    SetBad(kMirror, how);
    ClearSectorErases();
    CHECK(!SaveCalibration(&s, Calibration(-0.05f)));
    CHECK(SameCalibration(s, calibration));
    const int tries = SectorErases(kMirror);
    for (int i = 0; i < 4; ++i) {
      s.mutable_state()->gain = uint8_t(90 + i);
      CHECK(s.SaveState());
    }
    CHECK(s.chunk_storage_.next_state_chunk_index_ == next + 4);
    {
      Settings loaded;
      CHECK(loaded.Init(false) && SameState(loaded, s.state()));
      CHECK(StockLoads(calibration, s.state()));
    }
    const bool kept = MirrorHolds(calibration);
    CHECK(kept == (how < BAD_ERASE_HALF));
    while (s.chunk_storage_.next_state_chunk_index_ <= kStateChunks) {
      CHECK(s.SaveState());
    }
    s.mutable_state()->gain = 89;
    CHECK(s.SaveState() == kept);
    CHECK(SectorErases(kMirror) == tries && SectorErases(kSector) == kept);
    SetGood();
    Settings loaded;
    CHECK(loaded.Init(false) && SameCalibration(loaded, calibration));
    CHECK((loaded.state().gain == 89) == kept);
  }
}

void TestFailedMirrorKeepsStateAcrossErase() {
  test_checker.Start("TestFailedMirrorKeepsStateAcrossErase");
  const PersistentData unit = Calibration(0.05f);
  int erased = 0;
  for (int cut = 1; cut <= 2; ++cut) {
    SetupFull(unit, false);
    Settings s;
    CHECK(s.Init(false));
    CHECK(s.chunk_storage_.next_state_chunk_index_ == kStateChunks + 1);
    ClearSectorErases();
    SetBad(kMirror, BAD_ERASE_REFUSED);
    CHECK(!SaveCalibration(&s, Calibration(0.1f)));
    CHECK(s.chunk_storage_.mirror_failed_ && MirrorHolds(unit));
    CHECK(SectorErases(kMirror) == kFlashAttempts);
    s.mutable_state()->gain = 57;
    const State saved = s.state();
    TestFlashBudget() = cut;
    CHECK(!s.SaveState());
    TestFlashBudget() = -1;
    CHECK(SectorErases(kMirror) == kFlashAttempts);
    SetGood();
    if (Flash::IsBlank(kSector, kSectorSize)) {
      ++erased;
      Settings boot;
      CHECK(boot.Init(false) && SameCalibration(boot, unit));
      CHECK(SameState(boot, saved));
    }
  }
  CHECK(erased == 1);
}

// The same when a recalibration was first refused for a low supply, which
// alone makes the next save rewrite the sector.
void TestFailedMirrorAfterRefusal() {
  test_checker.Start("TestFailedMirrorAfterRefusal");
  const PersistentData calibration = Calibration(0.1f);
  Setup(calibration, 5);
  Settings s;
  CHECK(s.Init(false));
  const uint16_t next = s.chunk_storage_.next_state_chunk_index_;
  TestFlash().supply_low = true;
  CHECK(!SaveCalibration(&s, Calibration(-0.05f)));
  TestFlash().supply_low = false;
  CHECK(!s.chunk_storage_.mirror_failed_);
  SetBad(kMirror, BAD_ERASE_HALF);
  CHECK(!SaveCalibration(&s, Calibration(-0.05f)));
  CHECK(s.chunk_storage_.mirror_failed_ && !MirrorHolds(calibration));
  ClearSectorErases();
  for (int i = 0; i < 4; ++i) {
    s.mutable_state()->gain = uint8_t(90 + i);
    CHECK(s.SaveState() && StockLoads(calibration, s.state()));
  }
  CHECK(s.chunk_storage_.next_state_chunk_index_ == next + 4);
  CHECK(SectorErases(kMirror) == 0 && SectorErases(kSector) == 0);
  SetGood();
}

// The failed mirror holds a newer calibration, whole: a retry of it that is
// refused for a low supply before the sector's erase leaves the free slots.
void TestFailedMirrorRefusedErase() {
  test_checker.Start("TestFailedMirrorRefusedErase");
  const PersistentData calibration = Calibration(0.1f);
  const PersistentData recalibrated = Calibration(-0.05f);
  Setup(calibration, 5);
  Settings s;
  CHECK(s.Init(false));
  const uint16_t next = s.chunk_storage_.next_state_chunk_index_;
  TestFlashLateError() = kMirror + kCalibrationChunk - 32;
  CHECK(!SaveCalibration(&s, recalibrated));
  TestFlashLateError() = 0;
  CHECK(s.chunk_storage_.mirror_failed_ && MirrorHolds(recalibrated));
  CHECK(SameCalibration(s, calibration));
  ClearSectorErases();
  TestFlash().supply_low = true;
  CHECK(!SaveCalibration(&s, recalibrated));
  TestFlash().supply_low = false;
  CHECK(SameCalibration(s, calibration));
  for (int i = 0; i < 4; ++i) {
    s.mutable_state()->gain = uint8_t(90 + i);
    CHECK(s.SaveState() && StockLoads(calibration, s.state()));
  }
  CHECK(s.chunk_storage_.next_state_chunk_index_ == next + 4);
  CHECK(SectorErases(kMirror) == 0 && SectorErases(kSector) == 0);
}

// With the mirror failed but still holding the calibration, a supply that
// dips as a State is appended, or drops once the sector is erased or holds
// only the calibration, refuses the save: the next one succeeds.
void TestFailedMirrorSupplyRefusal() {
  test_checker.Start("TestFailedMirrorSupplyRefusal");
  const PersistentData calibration = Calibration(0.1f);
  Setup(calibration, 5);
  Settings s;
  CHECK(s.Init(false));
  SetBad(kMirror, BAD_ERASE_HALF);
  CHECK(!SaveCalibration(&s, Calibration(-0.05f)));
  TestFlash().pvd_reads = 0;
  TestFlash().supply_dips = 2;
  CHECK(!s.SaveState() && s.supply_refused());
  TestFlash().supply_dips = 0;
  CHECK(s.SaveState());
  SetGood();

  for (int written = 0; written < 2; ++written) {
    Setup(calibration, 5);
    SetBad(kMirror, BAD_ERASE_REFUSED);
    Settings erased;
    CHECK(erased.Init(false));
    CHECK(!SaveCalibration(&erased, Calibration(-0.05f)));
    // The matching mirror takes State before the settings erase.
    TestFlash().supply_budget = 2 + written * kCalibrationChunk / 32;
    CHECK(!SaveCalibration(&erased, DensityOffset(0.749f)));
    CHECK(TestFlash().supply_low);
    CHECK(Flash::IsBlank(
        kSector + written * kCalibrationChunk,
        kSectorSize - written * kCalibrationChunk));
    CHECK(Flash::IsBlank(kSector, kCalibrationChunk) == !written);
    TestFlash().supply_low = false;
    CHECK(erased.SaveState() && StockLoads(calibration, erased.state()));
    SetGood();
  }
}

// The sector takes the mirror's calibration back, then the mirror fails:
// the sector still saves settings.
void TestFailedMirrorAfterRestore() {
  test_checker.Start("TestFailedMirrorAfterRestore");
  const PersistentData calibration = Calibration(0.1f);
  Setup(calibration, 5);
  TestFlashDamage(kSector + 32);
  TestFlash().supply_low = true;  // The restore is refused.
  Settings s;
  CHECK(s.Init(false) && SameCalibration(s, calibration));
  TestFlash().supply_low = false;
  SetBad(kMirror, BAD_ERASE_HALF);
  CHECK(!SaveCalibration(&s, Calibration(-0.05f)));
  s.mutable_state()->gain = 77;
  CHECK(s.SaveState() && s.SaveState());
  SetGood();
  CHECK(StockLoads(calibration, s.state()));
  Settings loaded;
  CHECK(loaded.Init(false) && SameState(loaded, s.state()));
  CHECK(SameCalibration(loaded, calibration));
}

// A recalibration whose mirror write reports an error, though the record is
// whole, beside factory values in the sector: the mirror's is the one in
// use, so the next save rewrites the sector with it.
void TestFailedMirrorChosenOverFactory() {
  test_checker.Start("TestFailedMirrorChosenOverFactory");
  const PersistentData recalibrated = Calibration(-0.05f);
  Setup(Factory(), 5);
  Settings s;
  CHECK(s.Init(false) && SameCalibration(s, Factory()));
  TestFlashLateError() = kMirror + kCalibrationChunk - 32;
  CHECK(!SaveCalibration(&s, recalibrated));
  TestFlashLateError() = 0;
  CHECK(s.chunk_storage_.mirror_failed_ && MirrorHolds(recalibrated));
  CHECK(SameCalibration(s, recalibrated));
  ClearSectorErases();
  s.mutable_state()->gain = 77;
  CHECK(s.SaveState() && StockLoads(recalibrated, s.state()));
  CHECK(SectorErases(kSector) == 1 && SectorErases(kMirror) == 0);
  CHECK(s.SaveState() && SectorErases(kSector) == 1);
}

// With the sector failed, the mirror keeps the calibration, and takes each
// save's State: they load if the sector's own are gone.
void TestFailedSectorKeepsMirror() {
  test_checker.Start("TestFailedSectorKeepsMirror");
  const PersistentData calibration = Calibration(0.1f);
  for (int how = 0; how < BAD_LAST; ++how) {
    SetupFull(calibration, false);
    Settings s;
    CHECK(s.Init(false));
    const State saved = s.state();
    SetBad(kSector, how);
    CHECK(!s.SaveState());
    ClearSectorErases();
    for (int i = 0; i < 4; ++i) {
      s.mutable_state()->gain = uint8_t(90 + i);
      CHECK(!s.SaveState());
      CHECK(!SaveCalibration(&s, Calibration(-0.05f)));
      CHECK(MirrorHolds(calibration));
    }
    CHECK(SectorErases(kSector) == 0 && SectorErases(kMirror) == 0);
    SetGood();
    Settings loaded;
    CHECK(loaded.Init(false) && SameCalibration(loaded, calibration));
    // A sector that still reads loads the settings it held.
    CHECK(SameState(loaded, how < BAD_ERASE_HALF ? saved : s.state()));
  }
}

// The supply drops at the read that checks the last failed erase.
void SupplyDropAfterLastErase() {
  if (SectorErases(TestFlash().bad_sector) == kFlashAttempts) {
    TestFlash().supply_low = true;
  }
}

// A rewrite refused for a low supply, at any of its checks or while its
// erase fails, is tried again at the next save, and succeeds.
void TestSupplyRefusalStillRetries() {
  test_checker.Start("TestSupplyRefusalStillRetries");
  const PersistentData calibration = Calibration(0.1f);
  for (int mirror = 0; mirror < 2; ++mirror) {
    int refusals = 0;
    for (int read = 1; read <= 32; ++read) {
      SetupFull(calibration, mirror);
      Settings s;
      CHECK(s.Init(false));
      s.mutable_state()->gain = 99;
      TestFlash().pvd_reads = 0;
      TestFlash().supply_dips = 1u << (read - 1);
      const bool saved = s.SaveState();
      TestFlash().supply_dips = 0;
      refusals += !saved;
      CHECK(saved || s.supply_refused());
      if (!CHECK(saved || s.SaveState())) {
        printf("  mirror %d read %d\n", mirror, read);
      }
      Settings loaded;
      CHECK(loaded.Init(false) && SameState(loaded, s.state()));
      CHECK(SameCalibration(loaded, calibration));
    }
    CHECK(refusals >= 6);
    // A long outage, with saves during it.
    SetupFull(calibration, mirror);
    Settings s;
    CHECK(s.Init(false));
    TestFlash().supply_low = true;
    ClearSectorErases();
    for (int i = 0; i < 10; ++i) {
      CHECK(!s.SaveState() && !SaveCalibration(&s, Calibration(-0.05f)));
    }
    CHECK(SectorErases(kSector) + SectorErases(kMirror) == 0);
    TestFlash().supply_low = false;
    CHECK(s.SaveState() && SaveCalibration(&s, Calibration(-0.05f)));
    // The supply is low by the end of the last failed erase.
    SetupFull(calibration, mirror);
    Settings late;
    CHECK(late.Init(false));
    SetBad(mirror ? kMirror : kSector, BAD_ERASE_UNCHANGED);
    ClearSectorErases();
    TestFlash().on_read = &SupplyDropAfterLastErase;
    CHECK(!late.SaveState() && late.supply_refused());
    TestFlash().on_read = NULL;
    TestFlash().supply_low = false;
    SetGood();
    CHECK(late.SaveState());
  }
  // A refusal from an earlier save doesn't excuse a failed recalibration.
  Setup(calibration, 5);
  Settings s;
  CHECK(s.Init(false));
  TestFlash().supply_low = true;
  CHECK(!s.SaveState() && s.supply_refused());
  TestFlash().supply_low = false;
  SetBad(kMirror, BAD_ERASE_REFUSED);
  ClearSectorErases();
  CHECK(!SaveCalibration(&s, Calibration(-0.05f)));
  CHECK(!SaveCalibration(&s, Calibration(-0.05f)));
  CHECK(SectorErases(kMirror) == kFlashAttempts);
  SetGood();
}

// A State copy that fails at power-up erased nothing: the next save rewrites
// the sector.
void TestFailedCopyStillRewrites() {
  test_checker.Start("TestFailedCopyStillRewrites");
  const PersistentData calibration = Calibration(0.1f);
  Setup(calibration, 10);
  TestFlashDamage(StateChunk(7));
  TestFlashFailures() = kFlashAttempts;
  ClearSectorErases();
  Settings s;
  CHECK(s.Init(false) && TestFlashFailures() == 0);
  CHECK(SectorErases(kSector) == 0);
  CHECK(s.SaveState() && SectorErases(kSector) == 1);
  CHECK(StockLoads(calibration, s.state()));
}

// A State copy refused for a low supply doesn't hide a sector that then
// fails with the supply good. The save still counts as refused in part.
void TestRefusedCopyFailedSector() {
  test_checker.Start("TestRefusedCopyFailedSector");
  SetupFull(Calibration(0.1f), false);
  Settings s;
  CHECK(s.Init(false));
  SetBad(kSector, BAD_ERASE_REFUSED);
  ClearSectorErases();
  TestFlash().pvd_reads = 0;
  TestFlash().supply_dips = 1u << 1;
  CHECK(!s.SaveState() && s.supply_refused());
  TestFlash().supply_dips = 0;
  CHECK(s.chunk_storage_.sector_failed_);
  CHECK(!s.SaveState() && !s.supply_refused());
  CHECK(SectorErases(kSector) == kFlashAttempts);
  CHECK(SectorErases(kMirror) == 0);
  SetGood();
}

// Saves around a failure: settings, a recalibration, then settings again.
// Returns the calibration in use.
PersistentData SavesAroundFailure(const PersistentData& recalibrated) {
  Settings s;
  s.Init(false);
  s.mutable_state()->gain = 99;
  s.SaveState();
  SaveCalibration(&s, recalibrated);
  s.mutable_state()->gain = 98;
  s.SaveState();
  s.SaveState();
  return s.persistent_data();
}

// A power cut before, or halfway through, each write and erase around a
// failure, with the sector bad or good again at the next power-up, never
// loses or changes the calibration: it is the old one or the new one whole.
void TestFailedRewritePowerCuts() {
  test_checker.Start("TestFailedRewritePowerCuts");
  const PersistentData old_calibration = Calibration(0.1f);
  const PersistentData new_calibration = Calibration(-0.05f);
  static Bank from;
  static Bank cut_bank;
  int cuts = 0;
  for (int i = 0; i < 8 * BAD_LAST; ++i) {
    const uint32_t sector = i & 1 ? kMirror : kSector;
    const bool torn_mirror = i & 2;
    const bool full = i & 4;
    const int how = i / 8;
    if (full) {
      SetupFull(old_calibration, torn_mirror);
    } else {
      Setup(old_calibration, 5);
      if (torn_mirror) {
        TearMirror();
      }
    }
    TakeBank(&from);
    bool more = true;
    for (int cut = 0; more; ++cut) {
      for (int torn = 0; torn < 2; ++torn) {
        RestoreBank(from);
        SetBad(sector, how);
        TestFlashBudget() = cut;
        const PersistentData in_use = SavesAroundFailure(new_calibration);
        more = TestFlashBudget() == 0;
        TestFlashBudget() = -1;
        if (more && torn) {
          // The word being programmed is left unreadable.
          static Bank next;
          TakeBank(&cut_bank);
          const uint32_t writes = test_writes;
          RestoreBank(from);
          TestFlashBudget() = cut;
          SavesAroundFailure(new_calibration);
          const uint32_t before = test_writes - writes;
          RestoreBank(from);
          TestFlashBudget() = cut + 1;
          SavesAroundFailure(new_calibration);
          TestFlashBudget() = -1;
          const bool programmed = test_writes - writes > 2 * before;
          TakeBank(&next);
          RestoreBank(cut_bank);
          if (programmed) {
            TestFlashDamage(TestFlashProgrammed());
          } else {
            // Or the sector half erased, its other half as it was.
            for (int m = 0; m < 2; ++m) {
              Poke(m ? kMirror : kSector,
                  m ? next.data.mirror : next.data.sector, kSectorSize / 2);
            }
          }
        }
        TakeBank(&cut_bank);
        for (int bad = 0; bad < 2; ++bad) {
          RestoreBank(cut_bank);
          if (!bad) {
            SetGood();
          }
          Settings s;
          bool ok = s.Init(false) && !s.write_locked() &&
              (SameCalibration(s, old_calibration) ||
               SameCalibration(s, new_calibration));
          if (!more) {
            ok = ok && s.persistent_data().SameCalibration(in_use);
          }
          const PersistentData loaded = s.persistent_data();
          s.SaveState();
          Settings again;
          ok = ok && again.Init(false) && !again.write_locked() &&
              again.persistent_data().SameCalibration(loaded);
          if (!CHECK(ok)) {
            printf("  case %d cut %d torn %d bad %d\n", i, cut, torn, bad);
          }
          SetBad(sector, how);
          ++cuts;
        }
      }
    }
    SetGood();
  }
  CHECK(cuts > 1000);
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
  TestUnusableCalibrationWithoutMirror();
  TestStockCalibrationOutOfRange();
  TestOutOfRangePowerUp();
  TestOutOfRangeLocked();
  TestStoredCalibrationBits();
  TestDrizzletMirror();
  TestDrizzletPadding();
  TestDrizzletUnmarkedMirror();
  TestTuneupRebuildsMarkedMirror();
  TestDrizzletMirrorCuts();
  TestOutOfRangeOnlyMirror();
  TestStockBootAfterTuneupErase();
  TestFactoryPrimaryCopiesState();
  TestFactoryPrimaryPowerCuts();
  TestTuneupCopyAfterOptions();
  TestOutOfRangePowerCuts();
  TestFailedRecalibrationKeepsRecord();
  TestFirstMirrorWriteCut();
  TestLostCalibrationKeepsSectorState();
  TestRetirementMatchesInRange();
  TestMirrorMadeValidByErase();
  TestSectorMadeValidByErase();
  TestOneCutKeepsSelection();
  TestUnprogrammableSectorErases();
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
  TestSelectedCalibrationKept();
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
  TestFailedRewriteWaitsForPowerUp();
  TestFailedSectorKeepsDrizzletMirror();
  TestFailedMirrorKeepsSavingStates();
  TestFailedMirrorKeepsStateAcrossErase();
  TestFailedMirrorAfterRefusal();
  TestFailedMirrorRefusedErase();
  TestFailedMirrorSupplyRefusal();
  TestFailedMirrorAfterRestore();
  TestFailedMirrorChosenOverFactory();
  TestFailedSectorKeepsMirror();
  TestSupplyRefusalStillRetries();
  TestFailedCopyStillRewrites();
  TestRefusedCopyFailedSector();
  TestFailedRewritePowerCuts();
  test_checker.Start("main");
  CHECK(TestFlash().violations == 0);
  CHECK(TestFlash().wide_sectors == 0);
  return test_checker.failures() ? 1 : 0;
}
