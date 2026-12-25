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
// Frozen buffer backup tests.

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

#include "beads/test/test_checker.h"

#define private public
#include "stmlib/system/system_clock.h"
#include "beads/background_buffer_backup.h"
#include "beads/settings.h"
#undef private

#include "beads/dsp/delay_line.h"
#include "beads/dsp/processor.h"

bool test_locked = true;
int test_budget = -1;
int test_fail_at = 0;
int test_ops = 0;
int test_erases = 0;
int test_settings_erases = 0;
bool test_half_erase = false;
bool test_stale_flags = false;
int test_stuck_erases = 0;
namespace stmlib {

SystemClock system_clock;

}  // namespace stmlib

using namespace beads;
using namespace stmlib;

typedef BackgroundBufferBackup::BufferBackupHeader Header;
STATIC_ASSERT(sizeof(Header) == 32, one_flash_word);
STATIC_ASSERT(offsetof(Header, tag) == 0, tag);
STATIC_ASSERT(offsetof(Header, write_ptr) == 4, write_ptr);
STATIC_ASSERT(offsetof(Header, media) == 8, media);
STATIC_ASSERT(offsetof(Header, mono) == 9, mono);
STATIC_ASSERT(offsetof(Header, crc) == 12, crc);
STATIC_ASSERT(offsetof(Header, crc_tag) == 16, crc_tag);
STATIC_ASSERT(offsetof(Header, trimmed_frames) == 20, trimmed_frames);
STATIC_ASSERT(offsetof(Header, reserved) == 24, reserved);
STATIC_ASSERT(offsetof(Header, overhang) == 30, overhang);

const size_t kAudio = kDelayBufferSizeBits / 8;
uint8_t* const kFlash = reinterpret_cast<uint8_t*>(0x08100000);
Header* const kHeader = reinterpret_cast<Header*>(0x08100000);
const int kMaxDelay[] = { 384000, 256000, 256000, 192000 };
static Processor processor;

// Bitwise CRC-32 (ISO-HDLC), independent of stmlib's table.
uint32_t Crc(uint32_t crc, const void* data, size_t size) {
  const uint8_t* p = static_cast<const uint8_t*>(data);
  crc = ~crc;
  while (size--) {
    crc ^= *p++;
    for (int i = 0; i < 8; ++i) {
      crc = crc & 1 ? (crc >> 1) ^ 0xedb88320 : crc >> 1;
    }
  }
  return ~crc;
}

// The audio and the two bytes past it, which end a 12-bit buffer.
void Fill(uint8_t seed) {
  for (size_t i = 0; i < kAudio + 2; ++i) {
    processor.data_[i] = uint8_t(i * 7 + seed + (i >> 9));
  }
}

bool Restored(uint8_t seed) {
  for (size_t i = 0; i < kAudio; ++i) {
    if (processor.data_[i] != uint8_t(i * 7 + seed + (i >> 9))) {
      return false;
    }
  }
  return true;
}

struct Rig {
  Settings settings;
  BackgroundBufferBackup backup;
  // Power-up: settings from flash, then the backup, as in Init().
  bool Boot() {
    test_budget = -1;
    test_fail_at = 0;
    settings.Init(false);
    processor.configured_ = 0;
    processor.tails_rebuilt_ = 0;
    processor.write_ptr_ = 0;
    memset(processor.data_, 0, sizeof(processor.data_));
    system_clock.Init();
    backup.Init(&processor, &settings);
    return backup.Load();
  }
  void Autosave(bool on) {
    settings.mutable_state()->disable_autosave = !on;
    settings.SaveState();
  }
  // Freeze for 10 s, then run the main loop until the backup ends or the
  // power goes. Returns false on power loss.
  bool Freeze(int save_every) {
    for (int i = 0; i < 10000; ++i) {
      system_clock.Tick();
    }
    backup.Process(true);
    for (int i = 1; backup.busy(); ++i) {
      if (test_budget == 0) {
        return false;
      }
      if (save_every && i % save_every == 0) {
        settings.SaveState();
      }
      backup.Process(true);
    }
    return test_budget != 0;
  }
};

void Wipe() {
  TestFlashRepairAll();
  memset(kFlash, 255, 0x100000);
  test_ops = 0;
  test_erases = 0;
}

void Save(Processor::Media media, bool mono, int write_ptr, uint8_t seed) {
  Rig rig;
  rig.Boot();
  processor.Configure(media, mono);
  processor.write_ptr_ = write_ptr;
  Fill(seed);
  CHECK(rig.Freeze(0));
  CHECK(rig.settings.state().frozen);
}

void TestTrimBackup() {
  test_checker.Start("TestTrimBackup");
  for (int media = 0; media < 4; ++media) {
    for (int mono = 0; mono < 2; ++mono) {
      const int capacity = kMaxDelay[media] << mono;
      int lengths[4];
      lengths[0] = 0;
      lengths[1] = 1;
      lengths[2] = capacity / 2;
      lengths[3] = capacity;
      for (int i = 0; i < 4; ++i) {
        Wipe();
        Rig r;
        r.Boot();
        processor.Configure(Processor::Media(media), mono);
        processor.write_ptr_ = 123;
        processor.duration_ = lengths[i];
        Fill(3);
        CHECK(r.Freeze(0));
        CHECK(kHeader->trimmed_frames == uint32_t(capacity - lengths[i]));
        CHECK(r.Boot());
        CHECK(processor.duration_ == lengths[i]);
        CHECK(Restored(3));
      }
      kHeader->trimmed_frames = capacity + 1;
      kHeader->crc = 0;
      kHeader->crc = Crc(Crc(0, kFlash + 32, kAudio), kHeader, sizeof(Header));
      Rig invalid;
      CHECK(!invalid.Boot());
      CHECK(processor.configured_ == 0);
    }
  }
}

void TestFormat() {
  test_checker.Start("TestFormat");
  for (int media = 0; media < 4; ++media) {
    for (int mono = 0; mono < 2; ++mono) {
      Wipe();
      const int last = (kMaxDelay[media] << mono) - 1;
      Save(Processor::Media(media), mono, last, uint8_t(media * 2 + mono));
      // The fields the stock firmware reads.
      CHECK(kHeader->tag == 0x5a5a5246);
      CHECK(kHeader->write_ptr == last);
      CHECK(kHeader->media == media && kHeader->mono == mono);
      // Ours: all defined.
      CHECK(kHeader->padding[0] == 0 && kHeader->padding[1] == 0);
      CHECK(kHeader->crc_tag == 0x31435243);
      for (size_t i = 0; i < sizeof(kHeader->reserved); ++i) {
        CHECK(kHeader->reserved[i] == 0);
      }
      const uint8_t seed = uint8_t(media * 2 + mono);
      for (size_t i = 0; i < 2; ++i) {
        const size_t j = kAudio + i;
        CHECK(kHeader->overhang[i] == uint8_t(j * 7 + seed + (j >> 9)));
      }
      Header h = *kHeader;
      h.crc = 0;
      CHECK(kHeader->crc == Crc(Crc(0, kFlash + 32, kAudio), &h, sizeof(h)));
      Rig rig;
      CHECK(rig.Boot());
      CHECK(processor.media_ == media && processor.mono_ == mono);
      CHECK(processor.write_ptr_ == last);
      CHECK(Restored(uint8_t(media * 2 + mono)));
      CHECK(processor.data_[kAudio] == kHeader->overhang[0]);
      CHECK(processor.data_[kAudio + 1] == kHeader->overhang[1]);
      CHECK(processor.tails_rebuilt_ == 1);
    }
  }
  printf("PASS format, all media, mono and stereo\n");
}

// A backup written by the stock firmware: bytes 10-31 are stack leftovers.
void WriteStock(int media, int mono, int write_ptr, uint8_t seed) {
  Wipe();
  Rig rig;
  rig.Boot();
  rig.settings.mutable_state()->frozen = true;
  rig.settings.SaveState();
  Fill(seed);
  memcpy(kFlash + 32, processor.data_, kAudio);
  for (int i = 10; i < 32; ++i) {
    kFlash[i] = uint8_t(0xa5 ^ (i * 29));
  }
  kHeader->tag = 0x5a5a5246;
  kHeader->write_ptr = write_ptr;
  kHeader->media = media;
  kHeader->mono = mono;
}

typedef Item<RESOLUTION_12_BIT, 2> PackedStereoItem;

struct LegacyStereoItem {
  int16_t l : 12;
  int16_t r : 12;
} __attribute__((packed));

STATIC_ASSERT(sizeof(LegacyStereoItem) == 3, legacy_stereo_item_size);
STATIC_ASSERT(sizeof(PackedStereoItem) == 3, packed_stereo_item_size);

void TestPackedStereoFormat() {
  test_checker.Start("TestPackedStereoFormat");
  for (int l = -2048; l < 2048; ++l) {
    for (int r = -2048; r < 2048; ++r) {
      LegacyStereoItem legacy;
      legacy.l = l;
      legacy.r = r;
      FloatFrame frame;
      frame.l = l / 2048.0f;
      frame.r = r / 2048.0f;
      PackedStereoItem packed;
      packed.Store(0, frame);
      if (!CHECK(memcmp(&packed, &legacy, sizeof(legacy)) == 0)) {
        return;
      }
      memcpy(&packed, &legacy, sizeof(legacy));
      const IntFrame raw = packed.raw(0);
      const FloatFrame scaled = packed.value(0);
      if (!CHECK(raw.l == l && raw.r == r)
          || !CHECK(scaled.l == frame.l && scaled.r == frame.r)) {
        return;
      }
    }
  }
  const FloatFrame inputs[] = {
    { -1.0f / 32768.0f, 15.0f / 32768.0f },
    { -17.0f / 32768.0f, 1.25f },
    { -1.25f, -1.0f }
  };
  for (size_t i = 0; i < sizeof(inputs) / sizeof(inputs[0]); ++i) {
    LegacyStereoItem legacy;
    legacy.l = Clip16(static_cast<int32_t>(inputs[i].l * 32768.0f)) >> 4;
    legacy.r = Clip16(static_cast<int32_t>(inputs[i].r * 32768.0f)) >> 4;
    PackedStereoItem packed;
    packed.Store(0, inputs[i]);
    CHECK(memcmp(&packed, &legacy, sizeof(legacy)) == 0);
  }
  printf("PASS all 16,777,216 packed stereo pairs\n");
}

void TestFrozenTrimBackup() {
  test_checker.Start("TestFrozenTrimBackup");
  {
    Wipe();
    Save(Processor::MEDIA_DIGITAL, false, 123, 7);
    Rig r;
    CHECK(r.Boot());
    CHECK(processor.duration_ == kMaxDelay[3]);
    processor.duration_ = 0;
    r.backup.Process(true);
    CHECK(!r.settings.state().frozen);
    CHECK(!r.backup.busy());
    CHECK(!r.backup.previous_freeze_state_);
    CHECK(r.Freeze(0));
    CHECK(kHeader->trimmed_frames == uint32_t(kMaxDelay[3]));
    // The saved trim is kept: no save follows while the gate holds.
    for (int i = 0; i < 10; ++i) {
      r.backup.Process(true);
    }
    CHECK(r.settings.state().frozen && !r.backup.busy());
    CHECK(r.Boot());
    CHECK(processor.duration_ == 0);
    CHECK(Restored(7));
  }
}

// A stock backup has no CRC, and stock writes its header before the audio,
// so one cut short looks complete: none is restored (#484).
void TestStock() {
  test_checker.Start("TestStock");
  for (int media = 0; media < 4; ++media) {
    for (int mono = 0; mono < 2; ++mono) {
      WriteStock(media, mono, 123, 9);
      Rig r;
      CHECK(!r.Boot());
      CHECK(processor.configured_ == 0);
    }
  }
  // The next freeze saves over it.
  WriteStock(2, 0, 12345, 9);
  Rig rig;
  CHECK(!rig.Boot());
  processor.Configure(Processor::MEDIA_DIGITAL, false);
  Fill(4);
  CHECK(rig.Freeze(0));
  Rig after;
  CHECK(after.Boot() && Restored(4));
  // Out-of-range fields are refused even with a valid CRC.
  const int bad[][3] = {
    { 4, 0, 0 }, { 255, 0, 0 }, { 0, 2, 0 }, { 3, 0, -1 },
    { 3, 0, 192000 }, { 3, 1, 384000 }, { 0, 1, 768000 }, { 1, 0, 256000 },
  };
  for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
    Wipe();
    Save(Processor::MEDIA_DIGITAL, false, 123, 1);
    kHeader->media = bad[i][0];
    kHeader->mono = bad[i][1];
    kHeader->write_ptr = bad[i][2];
    kHeader->trimmed_frames = 0;
    kHeader->crc = 0;
    kHeader->crc = Crc(Crc(0, kFlash + 32, kAudio), kHeader, sizeof(Header));
    Rig refused;
    CHECK(!refused.Boot());
    CHECK(processor.configured_ == 0);
  }
  printf("PASS stock backups are not restored; out-of-range headers are "
      "refused\n");
}

void TestCorruption() {
  test_checker.Start("TestCorruption");
  const size_t offsets[] = { 20, 32, 32 + 12345, 32 + kAudio - 1, 4, 8, 9 };
  for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
    Wipe();
    Save(Processor::MEDIA_DIGITAL, false, 100, 5);
    // Header fields stay in range; only the CRC sees the change.
    kFlash[offsets[i]] ^= 1;
    Rig rig;
    CHECK(!rig.Boot());
  }
  // A half-erased sector in the middle of the audio.
  Wipe();
  Save(Processor::MEDIA_DIGITAL, false, 100, 5);
  memset(kFlash + 3 * 0x20000, 255, 0x10000);
  Rig rig;
  CHECK(!rig.Boot());
  printf("PASS corrupted audio or header is refused\n");
}

// With autosave off, interrupt a save over an old backup (a stock one is
// never loaded). Reboot must load one complete version, even after a
// partial erase.
void CheckPowerLoss(bool half, bool stock) {
  int checked = 0, loaded[3] = { 0, 0, 0 };
  for (int budget = 0; budget <= 24010; budget += budget < 40 ? 1 :
       budget < 23960 ? 997 : 1) {
    Wipe();
    if (stock) {
      WriteStock(Processor::MEDIA_DIGITAL, 0, 100, 1);
    } else {
      Save(Processor::MEDIA_DIGITAL, false, 100, 1);
    }
    {
      Rig rig;
      rig.Boot();
      rig.Autosave(false);
    }
    Rig rig;
    CHECK(!rig.Boot());  // Autosave off: not loaded, flag left set.
    CHECK(rig.settings.state().frozen);
    rig.Autosave(true);
    processor.Configure(Processor::MEDIA_DIGITAL, false);
    processor.write_ptr_ = 200;
    Fill(2);
    test_budget = budget;
    test_half_erase = half;
    rig.Freeze(0);
    test_half_erase = false;
    Rig after;
    if (after.Boot()) {
      // Every byte of one backup or the other.
      CHECK((processor.write_ptr_ == 200 && Restored(2)) ||
             (processor.write_ptr_ == 100 && Restored(1)));
      ++loaded[processor.write_ptr_ / 100];
    } else {
      ++loaded[0];
    }
    ++checked;
  }
  printf("PASS power loss at %d points%s%s: never restores a partial backup "
         "(old %d, new %d, none %d)\n", checked,
         half ? ", half-erased sectors" : "", stock ? ", stock old backup" : "",
         loaded[1], loaded[2], loaded[0]);
}

void TestFailedOperations() {
  test_checker.Start("TestFailedOperations");
  int checked = 0;
  for (int fail = 1; fail <= 24010; fail += fail < 40 ? 1 :
       fail < 23960 ? 997 : 1) {
    Wipe();
    Rig rig;
    rig.Boot();
    processor.Configure(Processor::MEDIA_CLEAN_TAPE, true);
    processor.write_ptr_ = 7;
    Fill(4);
    test_fail_at = test_ops + fail;
    rig.Freeze(0);
    if (rig.settings.state().frozen) {
      continue;  // The failure came after the backup: nothing to check.
    }
    CHECK(!rig.backup.busy());
    Rig after;
    CHECK(!after.Boot());
    // Unfreezing and freezing again saves normally.
    after.backup.Process(false);
    processor.Configure(Processor::MEDIA_CLEAN_TAPE, true);
    processor.write_ptr_ = 7;
    Fill(4);
    CHECK(after.Freeze(0));
    Rig again;
    CHECK(again.Boot() && Restored(4));
    ++checked;
  }
  printf("PASS flash errors at %d points abandon the backup cleanly\n",
      checked);
}

void TestSettingsSaves() {
  test_checker.Start("TestSettingsSaves");
  Wipe();
  Rig rig;
  rig.Boot();
  processor.Configure(Processor::MEDIA_DIRTY_TAPE, false);
  processor.write_ptr_ = 383999;
  Fill(6);
  CHECK(rig.Freeze(1000));  // A settings save every 1000 blocks.
  CHECK(rig.settings.state().frozen);
  Rig after;
  CHECK(after.Boot() && Restored(6));
  printf("PASS settings saves during a backup\n");
}

void TestFreezeDeadlineAndCancel() {
  test_checker.Start("TestFreezeDeadlineAndCancel");
  Wipe();
  Rig r;
  CHECK(!r.Boot());
  processor.Configure(Processor::MEDIA_DIGITAL, false);
  Fill(17);
  r.backup.Process(false);
  const int ops = test_ops;
  for (int i = 1; i < 10000; ++i) {
    system_clock.Tick();
    r.backup.Process(true);
    CHECK(!r.backup.busy() && test_ops == ops);
  }
  system_clock.Tick();
  r.backup.Process(true);
  CHECK(r.backup.busy() && test_ops == ops + 1);
  for (int i = 0; i < 10; ++i) {
    r.backup.Process(true);
  }
  CHECK(r.backup.remaining_bytes_ > 0 && r.backup.write_offset_ > 0);
  r.backup.Process(false);
  CHECK(!r.backup.busy() && kHeader->tag == 0xffffffff);
  for (size_t i = 0; i < sizeof(Header); ++i) {
    CHECK(kFlash[i] == 255);
  }
  CHECK(!r.settings.state().frozen);
  for (int i = 0; i < 10000; ++i) {
    system_clock.Tick();
  }
  CHECK(r.Freeze(0));
  CHECK(kHeader->tag == 0x5a5a5246 && r.settings.state().frozen);
  Rig after;
  CHECK(after.Boot() && Restored(17));
}

void Run(Rig& rig, bool freeze, uint32_t milliseconds) {
  for (uint32_t i = 0; i < milliseconds; ++i) {
    system_clock.Tick();
    rig.backup.Process(freeze);
  }
}

void TestModulatedFreeze() {
  test_checker.Start("TestModulatedFreeze");
  for (int on = 15000; on <= 25000; on += 10000) {
    Wipe();
    Rig rig;
    rig.Boot();
    for (int cycle = 0; cycle < 40; ++cycle) {
      Run(rig, true, on);
      Run(rig, false, 5000);
      CHECK(test_erases <= (on == 15000 ? 6 : 12));
      if (cycle >= 2) {
        CHECK(test_erases == (on == 15000 ? 6 : 12));
      }
    }
  }
}

void TestBackupBackoff() {
  test_checker.Start("TestBackupBackoff");
  Wipe();
  Rig rig;
  rig.Boot();
  uint32_t delay = 10000;
  for (int attempt = 0; attempt < 9; ++attempt) {
    const int erases = test_erases;
    Run(rig, true, delay - 1);
    CHECK(test_erases == erases);
    Run(rig, true, 1);
    CHECK(test_erases == erases + 1);
    rig.backup.Process(false);
    delay = delay < 320000 ? delay * 2 : 320000;
    CHECK(rig.backup.backup_delay_ == delay);
  }
  CHECK(!rig.Boot());
  CHECK(rig.backup.backup_delay_ == 10000);
}

// A finished backup also doubles the next wait (#476).
void TestBackupCompletionBackoff() {
  test_checker.Start("TestBackupCompletionBackoff");
  Wipe();
  Rig rig;
  rig.Boot();
  Run(rig, true, 10000);
  rig.backup.Process(false);
  Run(rig, true, 20000);
  while (rig.backup.busy()) {
    rig.backup.Process(true);
  }
  CHECK(rig.settings.state().frozen);
  CHECK(rig.backup.backup_delay_ == 20000);
  rig.backup.Process(false);
  CHECK(rig.backup.backup_delay_ == 40000);
  const int erases = test_erases;
  Run(rig, true, 39999);
  CHECK(test_erases == erases);
  Run(rig, true, 1);
  CHECK(test_erases == erases + 1);
}

// A slow LFO on FREEZE: each backup finishes, the waits still double.
void TestSlowFreezeCycles() {
  test_checker.Start("TestSlowFreezeCycles");
  Wipe();
  Rig rig;
  rig.Boot();
  uint32_t delay = 10000;
  for (int cycle = 0; cycle < 7; ++cycle) {
    const int erases = test_erases;
    Run(rig, true, delay - 1);
    CHECK(test_erases == erases && !rig.settings.state().frozen);
    Run(rig, true, 1);
    while (rig.backup.busy()) {
      rig.backup.Process(true);
    }
    CHECK(test_erases == erases + 6 && rig.settings.state().frozen);
    Run(rig, false, 5000);
    delay = delay < 320000 ? delay * 2 : 320000;
    CHECK(rig.backup.backup_delay_ == delay);
  }
  Run(rig, false, 55000);
  CHECK(rig.backup.backup_delay_ == 320000);
  Run(rig, false, 1);
  CHECK(rig.backup.backup_delay_ == 10000);
  // Forty 45 s cycles: three backups, the third cut short, then none.
  Wipe();
  rig.Boot();
  for (int cycle = 0; cycle < 40; ++cycle) {
    Run(rig, true, 45000);
    Run(rig, false, 5000);
    CHECK(test_erases == (cycle == 0 ? 6 : cycle == 1 ? 12 : 18));
  }
}

void TestBackupThawReset() {
  test_checker.Start("TestBackupThawReset");
  Wipe();
  Rig rig;
  rig.Boot();
  Run(rig, true, 10000);
  rig.backup.Process(false);
  Run(rig, false, 59000);
  CHECK(rig.backup.backup_delay_ == 20000);
  Run(rig, true, 10000);
  CHECK(test_erases == 1);
  rig.backup.Process(false);
  Run(rig, false, 59999);
  CHECK(rig.backup.backup_delay_ == 20000);
  Run(rig, false, 1);
  CHECK(rig.backup.backup_delay_ == 10000);
  Run(rig, true, 10000);
  CHECK(test_erases == 2);
}

void TestBackupEarlyCancel() {
  test_checker.Start("TestBackupEarlyCancel");
  Wipe();
  Rig rig;
  rig.Boot();
  for (int i = 0; i < 8; ++i) {
    Run(rig, true, 9999);
    rig.backup.Process(false);
    CHECK(test_erases == 0);
    CHECK(rig.backup.backup_delay_ == 10000);
  }
  Run(rig, true, 10001);
  while (rig.backup.busy()) {
    rig.backup.Process(true);
  }
  CHECK(test_erases == 6 && rig.settings.state().frozen);
}

void TestBackupClockWrap() {
  test_checker.Start("TestBackupClockWrap");
  Wipe();
  Rig rig;
  rig.Boot();
  // Start just before wrap; the doubled deadline crosses it.
  system_clock.count_ = UINT32_MAX - 15000;
  rig.backup.Process(false);
  Run(rig, true, 9999);
  CHECK(test_erases == 0 && !rig.backup.busy());
  Run(rig, true, 1);
  CHECK(test_erases == 1 && rig.backup.busy());
  rig.backup.Process(false);
  CHECK(!rig.backup.busy() && rig.backup.backup_delay_ == 20000);
  // The doubled deadline also crosses wrap, without starting early.
  Run(rig, true, 19999);
  CHECK(test_erases == 1 && !rig.backup.busy());
  Run(rig, true, 1);
  CHECK(test_erases == 2 && rig.backup.busy());
  rig.backup.Process(false);
  CHECK(rig.backup.backup_delay_ == 40000);
  // A fresh boot lets the thaw interval cross wrap as well.
  Wipe();
  CHECK(!rig.Boot());
  system_clock.count_ = UINT32_MAX - 15000;
  rig.backup.Process(false);
  Run(rig, true, 10000);
  rig.backup.Process(false);
  Run(rig, false, 59999);
  CHECK(rig.backup.backup_delay_ == 20000);
  Run(rig, false, 1);
  CHECK(rig.backup.backup_delay_ == 10000);
  Run(rig, true, 9999);
  CHECK(test_erases == 1 && !rig.backup.busy());
  Run(rig, true, 1);
  CHECK(test_erases == 2 && rig.backup.busy());
  while (rig.backup.busy()) {
    rig.backup.Process(true);
  }
  CHECK(rig.settings.state().frozen);
  CHECK(rig.backup.backup_delay_ == 10000);
}

void TestBackupRestoredThaw() {
  test_checker.Start("TestBackupRestoredThaw");
  Wipe();
  Save(Processor::MEDIA_DIGITAL, false, 123, 19);
  Rig rig;
  CHECK(rig.Boot() && Restored(19));
  const int erases = test_erases;
  Run(rig, true, 70000);
  CHECK(test_erases == erases && !rig.backup.busy());
  rig.backup.Process(false);
  const uint32_t released = system_clock.milliseconds();
  CHECK(rig.backup.thaw_start_time_ == released);
  CHECK(!rig.settings.state().frozen);
  CHECK(rig.backup.backup_delay_ == 10000);
  Run(rig, false, 59999);
  CHECK(rig.backup.thaw_start_time_ == released);
  CHECK(rig.backup.backup_delay_ == 10000);
  Run(rig, false, 1);
  CHECK(rig.backup.backup_delay_ == 10000);
  Fill(20);
  Run(rig, true, 9999);
  CHECK(test_erases == erases && !rig.backup.busy());
  Run(rig, true, 1);
  CHECK(test_erases == erases + 1 && rig.backup.busy());
  while (rig.backup.busy()) {
    rig.backup.Process(true);
  }
  CHECK(rig.settings.state().frozen);
  CHECK(rig.backup.backup_delay_ == 10000);
  Rig after;
  CHECK(after.Boot() && Restored(20));
}

bool Cleared() {
  for (size_t i = 0; i < kAudio; ++i) {
    if (processor.data_[i]) {
      return false;
    }
  }
  return true;
}

void TestDamagedBuffer() {
  test_checker.Start("TestDamagedBuffer");
  // An uncorrectable word in the header or in the audio (found by the CRC
  // pass); a stock backup is refused at its header.
  const uint32_t words[] = { 0, 32, 32 * 1000, 32 + kAudio - 32 };
  for (int stock = 0; stock < 2; ++stock) {
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); ++i) {
      Wipe();
      if (stock) {
        WriteStock(3, 0, 123, 7);
      } else {
        Save(Processor::MEDIA_DIGITAL, false, 123, 7);
      }
      TestFlashDamage(0x08100000 + words[i]);
      Rig r;
      memset(processor.data_, 0x55, kAudio);
      CHECK(!r.Boot());
      CHECK(!r.settings.write_locked());
      CHECK(Cleared());
      // Caught before the processor is touched.
      CHECK(processor.configured_ == 0);
      // The next freeze saves over it.
      processor.Configure(Processor::MEDIA_DIGITAL, false);
      Fill(8);
      CHECK(r.Freeze(0));
      CHECK(TestFlash().num_damaged == 0);
      Rig after;
      CHECK(after.Boot() && Restored(8));
    }
  }
  CHECK(TestFlash().violations == 0);
}

void TestFrozenNoReads() {
  test_checker.Start("TestFrozenNoReads");
  // Frozen after a load, or after a save, the main loop reads no flash, and
  // an unchanged trim (here not the full length) saves nothing.
  {
    Wipe();
    {
      Rig r;
      r.Boot();
      processor.Configure(Processor::MEDIA_DIGITAL, false);
      processor.duration_ = 1000;
      Fill(7);
      CHECK(r.Freeze(0));
    }
    Rig r;
    CHECK(r.Boot());
    const int reads = TestFlash().masked_reads;
    const int ops = test_ops;
    for (int i = 0; i < 100; ++i) {
      r.backup.Process(true);
    }
    CHECK(TestFlash().masked_reads == reads);
    CHECK(test_ops == ops);
    CHECK(r.settings.state().frozen);
    CHECK(!r.backup.busy());
  }
}

void TestStaleFlags() {
  test_checker.Start("TestStaleFlags");
  // An error flag left by an earlier operation: the HAL would refuse the
  // next erase or program, and the save be abandoned.
  Wipe();
  Rig r;
  r.Boot();
  processor.Configure(Processor::MEDIA_CLEAN_TAPE, false);
  Fill(5);
  const int erases = test_erases;
  test_stale_flags = true;
  CHECK(r.Freeze(0));
  test_stale_flags = false;
  CHECK(r.settings.state().frozen);
  CHECK(test_erases == erases + 6);  // None refused and retried.
  Rig after;
  CHECK(after.Boot() && Restored(5));
}

void TestLockedBackup() {
  test_checker.Start("TestLockedBackup");
  Wipe();
  Save(Processor::MEDIA_DIGITAL, false, 123, 7);
  // Both copies of the calibration lost.
  TestFlashDamage(0x081e0000 + 32);
  TestFlashDamage(0x081c0000 + 32);
  Rig r;
  CHECK(!r.Boot());  // The stored frozen flag isn't trusted.
  CHECK(r.settings.write_locked());
  const int erases = test_erases;
  const int ops = test_ops;
  processor.Configure(Processor::MEDIA_DIGITAL, false);
  Fill(9);
  r.Freeze(0);
  CHECK(test_erases == erases && test_ops == ops);
  CHECK(!r.settings.state().frozen);
  CHECK(!r.backup.busy());
  // Nor a program, even mid-save.
  r.backup.write_offset_ = 0;
  r.backup.remaining_bytes_ = kAudio;
  r.backup.WriteBlock();
  CHECK(test_ops == ops);
  TestFlashRepairAll();
}

void TestBackupLocksFlash() {
  test_checker.Start("TestBackupLocksFlash");
  for (int low_supply = 0; low_supply < 2; ++low_supply) {
    Wipe();
    Rig r;
    r.Boot();
    test_locked = true;
    TestFlash().supply_low = low_supply;
    r.backup.remaining_sectors_ = 6;
    r.backup.EraseSector();
    CHECK(test_locked);
    r.backup.remaining_bytes_ = kAudio;
    r.backup.write_offset_ = 0;
    r.backup.WriteBlock();
    CHECK(test_locked);
    TestFlash().supply_low = false;
  }
}

void TestEraseDamagedSectors() {
  test_checker.Start("TestEraseDamagedSectors");
  Wipe();
  Save(Processor::MEDIA_DIGITAL, false, 123, 7);
  TestFlashDamage(0x08120000 + 4096);
  TestFlashDamage(0x08180000 + 0x1ffe0);
  Rig r;
  r.Boot();
  uint8_t invalid[kProfileSize] = { 0 };
  r.settings.Init(false, invalid);
  CHECK(r.settings.profile_locked() && !r.settings.storage_damaged());
  int erases = test_erases;
  test_locked = true;
  // A refused erase, then one that does nothing: retried until blank.
  test_fail_at = test_ops + 1;
  test_stuck_erases = 1;
  r.backup.EraseDamagedSectors();
  test_fail_at = 0;
  CHECK(test_erases == erases + 4);
  CHECK(TestFlash().num_damaged == 0);
  CHECK(kFlash[0x20000] == 0xff && kFlash[0x80000] == 0xff);
  CHECK(TestFlash().wide_sectors == 0);
  // The other sectors are left as they were.
  CHECK(kHeader->tag == 0x5a5a5246 && kFlash[0x40000] != 0xff);
  // An erase that never works leaves the damage.
  TestFlashDamage(0x08140000);
  erases = test_erases;
  test_stuck_erases = 100;
  r.backup.EraseDamagedSectors();
  test_stuck_erases = 0;
  CHECK(test_erases == erases + 3);
  CHECK(TestFlash().num_damaged == 1);
  TestFlashRepairAll();
}

void TestRetriedBufferErase() {
  test_checker.Start("TestRetriedBufferErase");
  // A refused erase is retried, and the save completes.
  Wipe();
  Rig r;
  r.Boot();
  processor.Configure(Processor::MEDIA_DIGITAL, false);
  Fill(6);
  test_fail_at = test_ops + 1;
  CHECK(r.Freeze(0));
  test_fail_at = 0;
  CHECK(r.settings.state().frozen);
  Rig after;
  CHECK(after.Boot() && Restored(6));
}

void TestStuckBufferErase() {
  test_checker.Start("TestStuckBufferErase");
  // An erase that reports success but leaves the old backup: the save is
  // abandoned before any audio is written over it.
  Wipe();
  Save(Processor::MEDIA_DIGITAL, false, 123, 7);
  Rig r;
  CHECK(r.Boot());
  r.backup.Process(false);
  processor.Configure(Processor::MEDIA_DIGITAL, false);
  Fill(9);
  const int ops = test_ops;
  test_stuck_erases = 3;  // Every attempt.
  r.Freeze(0);
  test_stuck_erases = 0;
  CHECK(test_ops == ops + 3);
  CHECK(!r.settings.state().frozen);
  CHECK(!r.backup.busy());
  CHECK(TestFlash().wide_sectors == 0);
}

void TestPowerLoss() {
  test_checker.Start("TestPowerLoss");
  for (int i = 0; i < 4; ++i) {
    CheckPowerLoss(i & 1, i & 2);
  }
}

void TestLowSupplyBackup() {
  test_checker.Start("TestLowSupplyBackup");
  TestFlashPowerUp();
  // A low supply when the backup starts: no erase or program, and the save
  // is abandoned as a failed erase abandons it.
  Wipe();
  Save(Processor::MEDIA_DIGITAL, false, 123, 7);
  Rig r;
  CHECK(r.Boot());
  r.backup.Process(false);
  processor.Configure(Processor::MEDIA_DIGITAL, false);
  Fill(9);
  const int ops = test_ops;
  const int erases = test_erases;
  TestFlash().supply_low = true;
  r.Freeze(0);
  CHECK(test_ops == ops && test_erases == erases);
  CHECK(!r.backup.busy());
  CHECK(!r.settings.state().frozen);
  // Nor a program, even mid-save.
  r.backup.write_offset_ = 0;
  r.backup.remaining_bytes_ = kAudio;
  r.backup.WriteBlock();
  CHECK(test_ops == ops);
  CHECK(!r.backup.busy());
  // The old backup is still in flash, but no longer flagged.
  CHECK(kHeader->tag == 0x5a5a5246);
  Rig after;
  CHECK(!after.Boot());
  // With the supply back, thawing and freezing again saves normally.
  TestFlash().supply_low = false;
  after.backup.Process(false);
  processor.Configure(Processor::MEDIA_DIGITAL, false);
  Fill(9);
  CHECK(after.Freeze(0));
  Rig again;
  CHECK(again.Boot() && Restored(9));
  CHECK(TestFlash().low_supply_writes == 0);
}

// A thaw refused for a low supply is saved once the supply is back, so the
// discarded recording doesn't return at power-up (#483).
void TestLowSupplyThaw() {
  test_checker.Start("TestLowSupplyThaw");
  TestFlashPowerUp();
  Wipe();
  Rig r;
  r.Boot();
  processor.Configure(Processor::MEDIA_DIGITAL, false);
  Fill(5);
  CHECK(r.Freeze(0) && r.settings.state().frozen);
  TestFlash().supply_low = true;
  for (int i = 0; i < 100; ++i) {
    r.backup.Process(false);
  }
  CHECK(r.backup.thaw_pending_);
  TestFlash().supply_low = false;
  // Retries wait 10 s: dips at the save's own check meanwhile use none.
  for (int i = 0; i < 5; ++i) {
    TestFlash().pvd_reads = 0;
    TestFlash().supply_dips = 2;
    system_clock.Tick();
    r.backup.Process(false);
  }
  TestFlash().supply_dips = 0;
  CHECK(r.backup.thaw_pending_ && r.backup.thaw_retries_ == 0);
  // No retry while frozen again, where a backup may be under way.
  Run(r, true, 15000);
  CHECK(r.backup.thaw_pending_ && r.backup.thaw_retries_ == 0);
  CHECK(!r.backup.previous_freeze_state_);
  Run(r, false, 1);
  CHECK(!r.backup.thaw_pending_);
  CHECK(TestFlash().low_supply_writes == 0);
  Rig after;
  CHECK(!after.Boot());
  // Pending, then frozen again with a backup refused: one thaw saves once.
  Wipe();
  Rig twice;
  twice.Boot();
  processor.Configure(Processor::MEDIA_DIGITAL, false);
  Fill(5);
  CHECK(twice.Freeze(0));
  TestFlash().supply_low = true;
  twice.backup.Process(false);
  Run(twice, true, 20001);  // The finished backup doubled the wait.
  CHECK(twice.backup.thaw_pending_ && twice.backup.previous_freeze_state_);
  TestFlash().supply_low = false;
  const uint16_t index =
      twice.settings.chunk_storage_.next_state_chunk_index_;
  twice.backup.Process(false);
  CHECK(!twice.backup.thaw_pending_);
  CHECK(twice.settings.chunk_storage_.next_state_chunk_index_ == index + 1);
  // The same after a trim under a FREEZE gate, then a thaw.
  Wipe();
  Save(Processor::MEDIA_DIGITAL, false, 123, 6);
  Rig trimmed;
  CHECK(trimmed.Boot() && Restored(6));
  TestFlash().supply_low = true;
  processor.duration_ = 1000;
  trimmed.backup.Process(true);
  CHECK(trimmed.backup.thaw_pending_);
  // The supply back: saved once FREEZE falls, not while it is still high.
  TestFlash().supply_low = false;
  Run(trimmed, true, 9999);
  CHECK(trimmed.backup.thaw_pending_ && !trimmed.backup.busy());
  Run(trimmed, false, 10000);
  CHECK(!trimmed.backup.thaw_pending_);
  Rig later;
  CHECK(!later.Boot());
  // A brief dip at any one supply check of the thaw's save, even one only
  // the storage sees, a rewrite's included, or one that rebuilds the mirror
  // first: saved once the supply is back.
  for (int read = 1; read <= 32; ++read) {
    for (int full = 0; full < 3; ++full) {
      Wipe();
      Rig dip;
      dip.Boot();
      processor.Configure(Processor::MEDIA_DIGITAL, false);
      Fill(5);
      CHECK(dip.Freeze(0) && dip.settings.state().frozen);
      if (full) {
        dip.settings.chunk_storage_.next_state_chunk_index_ = 0xffff;
      }
      if (full == 2) {
        memset(kFlash + 0xc0000, 255, 0x20000);  // Sector 14, the mirror.
      }
      TestFlash().pvd_reads = 0;
      TestFlash().supply_dips = 1u << (read - 1);
      dip.backup.Process(false);
      TestFlash().supply_dips = 0;
      Run(dip, false, 10000);
      CHECK(!dip.backup.thaw_pending_);
      Settings loaded;
      CHECK(loaded.Init(false) && !loaded.state().frozen);
      // Nor does the dip keep later saves in RAM.
      dip.settings.mutable_state()->gain = 77;
      CHECK(dip.settings.SaveState());
      Rig dipped;
      CHECK(!dipped.Boot());
    }
  }
  // Any save such a dip fails is a low-supply refusal, so the thaw stays
  // pending rather than leaving it to a copy the save may have made.
  for (int read = 1; read <= 32; ++read) {
    for (int full = 0; full < 3; ++full) {
      Wipe();
      Rig refused;
      refused.Boot();
      if (full) {
        refused.settings.chunk_storage_.next_state_chunk_index_ = 0xffff;
      }
      if (full == 2) {
        memset(kFlash + 0xc0000, 255, 0x20000);
      }
      TestFlash().pvd_reads = 0;
      TestFlash().supply_dips = 1u << (read - 1);
      const bool saved = refused.backup.SaveState(false);
      TestFlash().supply_dips = 0;
      CHECK(saved || refused.settings.supply_refused());
    }
  }
  // A supply that dips at the storage's own check of every attempt: retries
  // after 10, 20 and 40 s, then none.
  Wipe();
  Rig flutter;
  flutter.Boot();
  processor.Configure(Processor::MEDIA_DIGITAL, false);
  Fill(5);
  CHECK(flutter.Freeze(0));
  TestFlash().supply_low = true;
  flutter.backup.Process(false);
  TestFlash().supply_low = false;
  CHECK(flutter.backup.thaw_pending_);
  int attempts = 0;
  for (int ms = 1; ms < 175000; ++ms) {
    system_clock.Tick();
    TestFlash().pvd_reads = 0;
    TestFlash().supply_dips = 2;  // The read after the retry's own.
    if (ms == 20000) {
      flutter.backup.Restart();  // An engine change keeps the count and wait.
    }
    flutter.backup.Process(false);
    if (TestFlash().pvd_reads > 1) {
      ++attempts;
      CHECK(ms == (attempts == 1 ? 10000 : attempts == 2 ? 30000 : 70000));
    }
  }
  TestFlash().supply_dips = 0;
  CHECK(attempts == 3 && flutter.backup.thaw_pending_);
  // A new thaw starts the retries over.
  flutter.backup.previous_freeze_state_ = true;
  TestFlash().supply_low = true;
  flutter.backup.Process(false);
  TestFlash().supply_low = false;
  CHECK(flutter.backup.thaw_pending_);
  Run(flutter, false, 10000);
  CHECK(!flutter.backup.thaw_pending_);
  Rig thawed;
  CHECK(!thawed.Boot());
}

void TestSupplyDropBackup() {
  test_checker.Start("TestSupplyDropBackup");
  TestFlashPowerUp();
  // A supply drop at each step stops the save; only a complete save loads,
  // and the next save completes.
  const int last = 6 + 24000 + 1 + int((8 + sizeof(State) + 31) / 32);
  const int drops[] = { 1, 5, 6, 7, 12000, 24005, 24006, 24007, last - 1,
      last };
  for (size_t i = 0; i < sizeof(drops) / sizeof(drops[0]); ++i) {
    Wipe();
    Save(Processor::MEDIA_DIGITAL, false, 100, 1);
    Rig r;
    CHECK(r.Boot());
    r.backup.Process(false);
    processor.Configure(Processor::MEDIA_DIGITAL, false);
    processor.write_ptr_ = 200;
    Fill(2);
    TestFlash().supply_budget = drops[i];
    r.Freeze(0);
    CHECK(TestFlash().supply_low);
    CHECK(!r.backup.busy());
    TestFlash().supply_low = false;
    TestFlash().supply_budget = 0;
    Rig after;
    if (drops[i] == last) {
      CHECK(after.Boot() && processor.write_ptr_ == 200 && Restored(2));
    } else {
      CHECK(!after.Boot());
    }
    after.backup.Process(false);
    processor.Configure(Processor::MEDIA_DIGITAL, false);
    processor.write_ptr_ = 300;
    Fill(3);
    CHECK(after.Freeze(0));
    Rig again;
    CHECK(again.Boot() && processor.write_ptr_ == 300 && Restored(3));
  }
  CHECK(TestFlash().low_supply_writes == 0);
}

void TestRetryWhileFrozen() {
  test_checker.Start("TestRetryWhileFrozen");
  const int drops[] = { 1, 6, 24006 };
  for (size_t i = 0; i < sizeof(drops) / sizeof(drops[0]); ++i) {
    Wipe();
    Rig r;
    CHECK(!r.Boot());
    processor.Configure(Processor::MEDIA_DIGITAL, false);
    Fill(23);
    TestFlash().supply_budget = drops[i];
    r.Freeze(0);
    CHECK(TestFlash().supply_low && !r.backup.busy());
    CHECK(!r.settings.state().frozen);
    TestFlash().supply_low = false;
    const int erases = test_erases;
    for (int ms = 0; ms < 9999; ++ms) {
      system_clock.Tick();
      r.backup.Process(true);
    }
    CHECK(test_erases == erases);
    system_clock.Tick();
    r.backup.Process(true);
    CHECK(test_erases == erases + 1);
    while (r.backup.busy()) {
      r.backup.Process(true);
    }
    CHECK(r.settings.state().frozen);
    Rig after;
    CHECK(after.Boot() && Restored(23));
  }
}

void TestBackupRetryLimit() {
  test_checker.Start("TestBackupRetryLimit");
  Wipe();
  Rig r;
  CHECK(!r.Boot());
  processor.Configure(Processor::MEDIA_DIGITAL, false);
  test_fail_at = test_ops + 7;
  CHECK(r.Freeze(0));
  for (int delay = 10000; delay <= 40000; delay *= 2) {
    const int ops = test_ops;
    test_fail_at = ops + 7;
    Run(r, true, delay - 1);
    CHECK(test_ops == ops);
    Run(r, true, 6);
    CHECK(test_ops == ops + 7);
    CHECK(!r.backup.busy() && !r.settings.state().frozen);
  }
  const int ops = test_ops;
  test_fail_at = 0;
  Run(r, true, 640000);
  CHECK(test_ops == ops);
  CHECK(!r.settings.state().frozen);
}

void TestBackupRetryStateSave() {
  test_checker.Start("TestBackupRetryStateSave");
  Wipe();
  Rig rig;
  CHECK(!rig.Boot());
  processor.Configure(Processor::MEDIA_DIGITAL, false);
  processor.write_ptr_ = 345;
  Fill(24);
  // Supply falls after the header is programmed, before the settings flag.
  const int erases = test_erases;
  TestFlash().supply_budget = 24007;
  CHECK(rig.Freeze(0));
  CHECK(TestFlash().supply_low && kHeader->tag == 0x5a5a5246);
  const int ops = test_ops;
  Run(rig, true, 10000);
  CHECK(test_ops == ops);  // The first retry still has low supply.
  TestFlash().supply_low = false;
  Run(rig, true, 19999);
  CHECK(test_ops == ops);
  Run(rig, true, 1);
  CHECK(test_ops > ops && test_erases == erases + 6);
  Rig after;
  CHECK(after.Boot() && processor.write_ptr_ == 345 && Restored(24));
}

void TestBackupRetryStateExhausted() {
  test_checker.Start("TestBackupRetryStateExhausted");
  Wipe();
  Rig rig;
  CHECK(!rig.Boot());
  processor.Configure(Processor::MEDIA_DIGITAL, false);
  Fill(25);
  TestFlash().supply_budget = 24007;
  CHECK(rig.Freeze(0));
  CHECK(TestFlash().supply_low && kHeader->tag == 0x5a5a5246);
  Run(rig, true, 70000);
  CHECK(!rig.backup.saving() && !rig.settings.state().frozen);
  TestFlash().supply_low = false;
  // An unrelated settings save must not commit the abandoned frozen flag.
  rig.Autosave(true);
  Rig after;
  CHECK(!after.Boot());
}

// A word programmed without error that reads back wrong: the frozen flag is
// not saved and nothing is erased again until the next freeze.
void TestMiswrittenBackup() {
  test_checker.Start("TestMiswrittenBackup");
  // The header, then the first, a middle and the last audio word.
  const uint32_t words[] = { 0, 32, 32 * 1000, uint32_t(kAudio) };
  for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); ++i) {
    for (int bad = 0; bad < 2; ++bad) {
      Wipe();
      Rig r;
      r.Boot();
      processor.Configure(Processor::MEDIA_DIGITAL, false);
      Fill(8);
      TestFlash().miswritten_word = bad ? 0x08100000 + words[i] : 0;
      CHECK(r.Freeze(0));
      TestFlash().miswritten_word = 0;
      Run(r, true, 640000);
      CHECK(test_erases == 6);
      CHECK(r.settings.state().frozen == !bad);
      if (bad) {
        // The next freeze saves, after the usual doubled wait.
        r.backup.Process(false);
        Run(r, true, 20000);
        while (r.backup.busy()) {
          r.backup.Process(true);
        }
        CHECK(r.settings.state().frozen);
        CHECK(test_erases == 12);
      }
      Rig after;
      CHECK(after.Boot() && Restored(8));
    }
  }
}

// Saves the State until the next save would erase: finds that save, then
// puts flash back and stops one short of it.
void FillStateJournal() {
  const std::vector<uint8_t> flash(kFlash, kFlash + 0x100000);
  int saves = 0;
  {
    Rig r;
    r.Boot();
    const int erases = test_settings_erases;
    while (test_settings_erases == erases && saves < 100000) {
      CHECK(r.settings.SaveState());
      ++saves;
    }
  }
  memcpy(kFlash, &flash[0], flash.size());
  Rig r;
  r.Boot();
  for (int i = 1; i < saves; ++i) {
    CHECK(r.settings.SaveState());
  }
}

// The frozen flag's save, with the State journal full, rewrites the settings
// sector. Power cut at each operation of it, mid-erase too: the State, options
// and calibration still load, and so does the backup or nothing (ST AN3969).
void TestCommitKeepsState() {
  test_checker.Start("TestCommitKeepsState");
  // The six erases, the audio and the header.
  const int backup_ops = 6 + int(kAudio / 32) + 1;
  int rewrites = 0;
  for (int half = 0; half < 2; ++half) {
    for (int after = 0; ; ++after) {
      Wipe();
      PersistentData calibration;
      {
        Rig r;
        r.Boot();
        r.settings.set_pitch_scale(PITCH_SCALE_PELOG);
        CHECK(r.settings.SaveOptions());
        // Marks the State: a lost one loads as zero.
        r.settings.mutable_state()->gain = 17;
        CHECK(r.settings.SaveState());
        calibration = r.settings.persistent_data_;
      }
      FillStateJournal();
      Rig r;
      r.Boot();
      processor.Configure(Processor::MEDIA_DIGITAL, false);
      Fill(11);
      const int erases = test_settings_erases;
      test_budget = backup_ops + after;
      test_half_erase = half;
      const bool completed = r.Freeze(0);
      test_half_erase = false;
      rewrites += test_settings_erases != erases;
      Rig next;
      const bool loaded = next.Boot();
      CHECK(next.settings.state().gain == 17);
      CHECK(next.settings.pitch_scale() == PITCH_SCALE_PELOG);
      CHECK(!memcmp(&next.settings.persistent_data_, &calibration,
          sizeof(calibration)));
      CHECK(!loaded || Restored(11));
      if (completed) {
        CHECK(loaded);
        break;
      }
    }
  }
  // The commit did rewrite, and was cut inside it.
  CHECK(rewrites > 2);
}

void OnUnmaskedRead(int) {
  printf("ERROR: %s: unmasked read of a damaged flash word\n",
      test_checker.test());
  _exit(1);
}

// The backup can erase sector 13 only after moving staged options back
// to sector 14.
struct Staged {
  uint32_t tag;
  uint16_t size;
  uint16_t checksum;
  OptionsRecord record;
  uint32_t generation;
};

// The cut came right after sector 14's erase; a low supply at power-up then
// refused the restore.
void BootStaged(Rig* r, Staged* staged) {
  Wipe();
  {
    Rig first;
    first.Boot();
    first.settings.set_pitch_scale(PITCH_SCALE_MINOR);
    CHECK(first.settings.SaveOptions());
    staged->tag = 0x52475453;  // STGR
    staged->size = sizeof(OptionsRecord) + sizeof(uint32_t);
    staged->record = first.settings.record_;
  }
  staged->record.values[0] = PITCH_SCALE_PELOG;
  staged->generation = 1 << 20;
  uint16_t sum = 0;
  const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&staged->record);
  for (size_t i = 0; i < staged->size; ++i) {
    sum += bytes[i];
  }
  staged->checksum = sum ^ 0xffff;
  TestFlashExpose(true);
  memset(kFlash + 0xc0000, 255, 0x20000);
  memcpy(kFlash + 0xc0000 - kStagingSize, staged, sizeof(*staged));
  TestFlashExpose(false);
  TestFlash().supply_low = true;
  r->Boot();
  TestFlash().supply_low = false;
  CHECK(r->settings.staging_needed());
  CHECK(r->settings.pitch_scale() == PITCH_SCALE_PELOG);
}

void TestStagedOptionsKept() {
  test_checker.Start("TestStagedOptionsKept");
  Staged staged;
  {
    Rig r;
    BootStaged(&r, &staged);
    r.backup.remaining_sectors_ = 6;
    while (r.backup.remaining_sectors_) {
      r.backup.EraseSector();
    }
    CHECK(!r.settings.staging_needed());
    Rig t;
    t.Boot();
    CHECK(t.settings.pitch_scale() == PITCH_SCALE_PELOG);
  }
  // While sector 14 refuses the record, sector 13 stays.
  Rig r;
  BootStaged(&r, &staged);
  TestFlash().refused_word = 0x081c0000 + 128;
  r.backup.remaining_sectors_ = 6;
  while (r.backup.remaining_sectors_) {
    r.backup.EraseSector();
  }
  CHECK(r.settings.staging_needed());
  CHECK(!memcmp(kFlash + 0xc0000 - kStagingSize, &staged, sizeof(staged)));
  TestFlash().refused_word = 0;
  Rig t;
  t.Boot();
  CHECK(!t.settings.staging_needed());
  CHECK(t.settings.pitch_scale() == PITCH_SCALE_PELOG);
}

int main() {
  setvbuf(stdout, NULL, _IONBF, 0);
  if (!CHECK(mmap(reinterpret_cast<void*>(0x08100000), 0x100000,
      PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED,
      -1, 0) == reinterpret_cast<void*>(0x08100000))) {
    return 1;
  }
  TestFlashGuard(&OnUnmaskedRead);
  TestFreezeDeadlineAndCancel();
  TestModulatedFreeze();
  TestBackupBackoff();
  TestBackupCompletionBackoff();
  TestSlowFreezeCycles();
  TestBackupThawReset();
  TestBackupEarlyCancel();
  TestBackupClockWrap();
  TestBackupRestoredThaw();
  TestTrimBackup();
  TestFrozenTrimBackup();
  TestFormat();
  TestStock();
  TestPackedStereoFormat();
  TestCorruption();
  TestPowerLoss();
  TestFailedOperations();
  TestSettingsSaves();
  TestDamagedBuffer();
  TestFrozenNoReads();
  TestStaleFlags();
  TestLockedBackup();
  TestBackupLocksFlash();
  TestEraseDamagedSectors();
  TestRetriedBufferErase();
  TestStuckBufferErase();
  TestLowSupplyBackup();
  TestLowSupplyThaw();
  TestRetryWhileFrozen();
  TestBackupRetryLimit();
  TestBackupRetryStateSave();
  TestBackupRetryStateExhausted();
  TestSupplyDropBackup();
  TestStagedOptionsKept();
  TestMiswrittenBackup();
  TestCommitKeepsState();
  return test_checker.failures() ? 1 : 0;
}
