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
// stmlib's ChunkStorage for the settings sector, checking every flash
// operation. A corrected ECC error left over from an earlier read makes the
// HAL refuse the next erase or program; stmlib ignores the result, and the
// records are then written over unerased flash, which reads back as an
// uncorrectable error and crashes the module at every start. Here the error
// flags are cleared first, every result is checked, and a record is only
// programmed onto blank flash and read back, past the D-cache. Same layout
// and records as stmlib's.
//
// Every read is masked (beads/drivers/flash.h), so an uncorrectable ECC word
// no longer crashes the module. Before each erase of the sector, the
// calibration about to be written is verified in a mirror sector, so a power
// cut after the erase can't lose it. Settings decides what a lost
// calibration means; Lock stops all writes to bank 2 until a repair. An
// erase or program refused for a low supply fails like any other.
//
// The mirror sector also keeps a journal of Drizzlet's own records after its
// calibration, in fixed slots as the states are. Either sector is erased only
// while the other holds a usable calibration, read back from flash; the only
// exception is a store with no usable calibration anywhere.
//
// Neither erase can lose the newest State or record: the other sector gets
// a copy first. The calibration trailers identify which generation survived.

#ifndef BEADS_SETTINGS_STORAGE_H_
#define BEADS_SETTINGS_STORAGE_H_

#include <stm32h7xx_hal.h>

#include <algorithm>
#include <cstring>

#include "stmlib/stmlib.h"
#include "stmlib/system/storage.h"

#include "beads/drivers/flash.h"

namespace beads {

const int kFlashAttempts = 3;
// The tail of the sector before the mirror, past the frozen buffer: a
// record staged there while the mirror is erased in the old order.
const uint32_t kStagingSize = 16384;

// What Init found in the settings sector.
enum StorageStatus {
  STORAGE_OK,
  // Blank sector and mirror: a new module. The defaults were written.
  STORAGE_NEW,
  // The calibration survived, in the sector or in its mirror, but no state
  // did. Nothing written.
  STORAGE_RESTORED,
  // The calibration is unreadable or invalid in a sector that isn't blank;
  // the states before the first bad one loaded. Nothing written.
  STORAGE_CALIBRATION_LOST,
  // Blank sector, and a mirror that isn't blank but holds no calibration.
  // Nothing written.
  STORAGE_DAMAGED
};

template<
    uint32_t sector_index,
    uint32_t mirror_sector_index,
    typename PersistentData,
    typename StateData,
    typename RecordData>
class ChunkStorage {
 private:
  struct ChunkHeader {
    uint32_t tag;
    uint16_t size;
    uint16_t checksum;
  };

  enum {
    // Record bytes past these are reserved, 0xff, and not carried.
    CARRIED_RECORD_SIZE = 30
  };

  // The settings calibration carries State and options in padding stock
  // ignores. Both sectors use the trailer to identify their generation.
  struct Trailer {
    uint16_t record_checksum;  // Of the whole record.
    uint8_t record[CARRIED_RECORD_SIZE];
    StateData state;
    uint32_t generation;
    // From this mirror generation on, the mirror's journal counts.
    uint32_t mirror_generation;
    uint16_t marker;
    uint16_t reserved[3];
  };

  // State saved before a settings erase, with the new generation and a
  // fingerprint of the old contents.
  struct StateCopy {
    StateData state;
    uint32_t generation;
    uint32_t crc;
    uint16_t first;
    uint16_t states;
    enum { tag = 0x59504353 };  // SCPY
  };

  // The newest record, staged before a mirror erase no settings sector
  // calibration can announce, with the mirror generation that follows.
  struct StagedRecord {
    RecordData record;
    uint32_t generation;
    enum { tag = 0x52475453 };  // STGR
  };

  STATIC_ASSERT(sizeof(Trailer) ==
      sizeof(static_cast<PersistentData*>(0)->padding), trailer_size);
  STATIC_ASSERT(sizeof(ChunkHeader) + sizeof(StateCopy) <= 64 &&
      sizeof(ChunkHeader) + sizeof(RecordData) == 64, slot_size);

  enum {
    FLASH_STORAGE_BASE = stmlib::Sector<sector_index>::start,
    FLASH_STORAGE_LAST = stmlib::Sector<sector_index + 1>::start,
    MIRROR_BASE = stmlib::Sector<mirror_sector_index>::start,
    MIRROR_LAST = stmlib::Sector<mirror_sector_index + 1>::start,
    STAGING_BASE = MIRROR_BASE - kStagingSize,
    SLOTS = (MIRROR_LAST - MIRROR_BASE - 128) / 64,
  };

  enum {
    BLOCK_SIZE = 32,  // Must be a power of 2!
  };

  enum {
    SECTOR_MARKER = 0x5341,  // AS
    MIRROR_MARKER = 0x424d,  // MB
    // Slots kept for State copies.
    RESERVED_SLOTS = 4
  };

  enum ChunkStatus {
    CHUNK_VALID,
    CHUNK_INVALID,
    CHUNK_UNREADABLE
  };

 public:
  // Whether a calibration that passes its checks is also usable.
  typedef bool (*CalibrationCheck)(
      const PersistentData& data,
      const PersistentData& reference);

  ChunkStorage() : sector_rewritten_(false),
      rewrite_deferred_(false), prepared_state_(NULL), record_follows_(false),
      check_(NULL), sane_(NULL), reference_(NULL) { }
  ~ChunkStorage() { }

  // Without a check, any calibration that passes its checks is usable. One
  // that is only sane is used where ReadSaneCalibration finds it.
  void set_calibration_check(
      CalibrationCheck check,
      CalibrationCheck sane,
      const PersistentData* reference) {
    check_ = check;
    sane_ = sane;
    reference_ = reference;
  }

  // Initialize blank storage or finish an interrupted first State write.
  // Options load first; the caller chooses calibration before any write.
  StorageStatus Init(
      PersistentData* persistent_data,
      StateData* state_data,
      RecordData* record_data,
      bool protect) {
    persistent_data_ = persistent_data;
    state_data_ = state_data;
    record_data_ = record_data;
    locked_ = false;
    Protect(protect);
    recovering_ = false;
    mirror_checked_ = false;
    compaction_failed_ = false;
    failed_slot_ = 0;
    rewrite_failed_ = sector_failed_ = mirror_failed_ = false;
    rewrite_deferred_ = false;
    low_readings_ = save_readings_ = 0;
    refused_state_chunk_index_ = REWRITE_NEEDED;

    StorageStatus status = Load(
        persistent_data, state_data, &next_state_chunk_index_);
    LoadStaged();
    record_found_ = LoadRecord();
    Trailer trailer;
    StateCopy copy;
    if (status == STORAGE_NEW) {
      RestorePersistentData();
    } else if (!StateInSector()) {
      // The State of a rewrite cut short.
      if (ReadCopy(&copy) == CHUNK_VALID) {
        *state_data = copy.state;
      }
    } else if (next_state_chunk_index_ == REWRITE_NEEDED && \
        SectorTrailer(&trailer)) {
      // Cut after the calibration, which carries the State: put it back
      // first, or the boot rewrites the sector.
      *state_data = trailer.state;
      HAL_FLASH_Unlock();
      const bool blank = Flash::IsBlank(chunk_address(1),
          FLASH_STORAGE_LAST - chunk_address(1));
      const uint32_t readings = low_readings_;
      if (status == STORAGE_RESTORED && blank && \
          WriteChunk(chunk_address(1), state_data)) {
        next_state_chunk_index_ = 2;
        status = STORAGE_OK;
      } else if (status == STORAGE_RESTORED && blank && !locked() && \
          SupplyHeld(readings) && \
          Flash::IsBlank(chunk_address(1), ChunkSize<StateData>())) {
        // Slot 1 refuses, still blank: the trailer holds the State (#488).
        refused_state_chunk_index_ = 1;
        status = STORAGE_OK;
      }
      HAL_FLASH_Lock();
    }
    return status;
  }

  // Damaged storage: nothing is erased or programmed until Repair.
  void Lock() {
    locked_ = true;
    next_state_chunk_index_ = REWRITE_NEEDED;
  }

  bool Recover(PersistentData* persistent_data, StateData* state_data) {
    persistent_data_ = persistent_data;
    state_data_ = state_data;
    ReadCalibration(chunk_address(0), persistent_data_);
    return RewriteSector();
  }

  // Rewrites a damaged sector from RAM, past the lock, and checks that it
  // loads back as written. Writes stay locked if it fails.
  bool Repair() {
    locked_ = false;
    recovering_ = true;
    RewriteSector();
    PersistentData persistent_data;
    StateData state_data;
    uint16_t next_index;
    locked_ = next_state_chunk_index_ != 2 || \
        Load(&persistent_data, &state_data, &next_index) != STORAGE_OK || \
        next_index != 2 || \
        memcmp(&persistent_data, persistent_data_, sizeof(PersistentData)) || \
        memcmp(&state_data, state_data_, sizeof(StateData)) || \
        !Flash::IsBlank(
            chunk_address(2), FLASH_STORAGE_LAST - chunk_address(2));
    if (locked_) {
      next_state_chunk_index_ = REWRITE_NEEDED;
    }
    recovering_ = false;
    return !locked_;
  }

  bool SaveState(bool* skipped_for_low_supply = NULL) {
    save_readings_ = low_readings_;
    if (locked() || (refused_state_chunk_index_ == 1 && !rewrite_deferred_)) {
      return false;  // Slot 1 refused after a rewrite: in RAM until power-up.
    }
    if (SupplyLow()) {
      if (skipped_for_low_supply) {
        *skipped_for_low_supply = true;
      }
      return false;  // Kept in RAM; the next save writes it.
    }
    const uint32_t address = chunk_address(next_state_chunk_index_);
    const size_t size = ChunkSize<StateData>();
    // Do not append in a gap ahead of data stock could read or fault on,
    // nor where a copy in the mirror overrides the sector.
    if (address + size > FLASH_STORAGE_LAST ||
        (address + 2 * size <= FLASH_STORAGE_LAST &&
            !Flash::IsBlank(address + size, size)) ||
        !StateInSector()) {
      return RewriteSector();
    } else {
      HAL_FLASH_Unlock();
      const uint32_t readings = low_readings_;
      const bool saved = WriteChunk(address, state_data_);
      HAL_FLASH_Lock();
      if (saved) {
        if (next_state_chunk_index_ == refused_state_chunk_index_) {
          refused_state_chunk_index_ = REWRITE_NEEDED;
        }
        next_state_chunk_index_++;
        return true;
      }
      // One rewrite can recover a torn record. A slot that still refuses
      // writes after that keeps later saves in RAM while it is unusable.
      if (next_state_chunk_index_ == refused_state_chunk_index_ ||
          !SupplyHeld(readings)) {
        return false;
      }
      const uint16_t refused = next_state_chunk_index_;
      if (!RewriteSector()) {
        return false;
      }
      refused_state_chunk_index_ = refused;
      return true;
    }
  }

  bool SavePersistentData() {
    const PersistentData requested = *persistent_data_;
    const bool saved = RewriteSector();
    PersistentData durable;
    return saved && ReadPersistentData(&durable) &&
        !memcmp(&requested, &durable, sizeof(PersistentData));
  }

  // The usable calibration selected at boot, even after a partial rewrite.
  bool ReadPersistentData(PersistentData* data) {
    return (ReadCalibration(chunk_address(0), data) == CHUNK_VALID &&
            Usable(*data)) ||
        (ReadCalibration(MIRROR_BASE, data) == CHUNK_VALID &&
            Usable(*data)) ||
        ReadSaneCalibration(data);
  }

  // A calibration that is sane, not usable: the settings sector's, if the
  // mirror holds none or the same one; the mirror's, if the sector's is lost.
  // A mirror with another firmware's padding isn't touched.
  bool ReadSaneCalibration(PersistentData* data);

  // The settings sector's calibration is valid, in range or not.
  bool sector_calibrated() {
    PersistentData data;
    return ReadCalibration(chunk_address(0), &data) == CHUNK_VALID;
  }

  // Appends the record, or compacts the mirror sector when it can't. False
  // leaves it in RAM for the next save.
  bool SaveRecord() {
    if (locked() || Flash::SupplyLow()) {
      return false;
    }
    HAL_FLASH_Unlock();
    bool saved = false;
    bool compact = true;
    const uint32_t address = record_address(next_record_index_);
    const size_t size = ChunkSize<RecordData>();
    StagedRecord staged;
    // Slots kept for the copies.
    if (next_record_index_ + RESERVED_SLOTS < copy_end_ &&
        Flash::IsBlank(address + size, size) &&
        MirrorMatches()) {
      const uint32_t readings = low_readings_;
      saved = WriteChunk(address, record_data_);
      if (saved) {
        record_slot_ = next_record_index_++;
        record_end_ = next_record_index_;
        // Past a slot boot can't read, it would never load: compact.
        if (!Loads(*record_data_)) {
          saved = false;
          next_record_index_ = REWRITE_NEEDED;
        }
      } else {
        // A slot that fails again after compaction, without a valid record
        // or a dip, defers further compaction until power-up.
        RecordData record;
        const bool held = SupplyHeld(readings);
        compaction_failed_ = compaction_failed_ || \
            (failed_slot_ == next_record_index_ && \
                ReadChunk(address, &record) != CHUNK_VALID && held);
        failed_slot_ = held ? next_record_index_ : failed_slot_;
        next_record_index_ = REWRITE_NEEDED;
      }
    } else if (StagedWins(&staged) && \
        staged.generation == MirrorGeneration() && SlotBlank(1)) {
      // The mirror was rebuilt for the staged record but its blank slot 1
      // failed: slot 1 once per power-up, else staged again. No erase.
      if (failed_slot_ != 1) {
        saved = AppendFirstRecord();
        failed_slot_ = saved ? 0 : 1;
      }
      saved = saved || \
          !memcmp(&staged.record, record_data_, sizeof(RecordData)) || \
          Stage(*record_data_, staged.generation);
      compact = false;  // A full staging area keeps the record in RAM.
    }
    if (!saved && compact) {
      saved = CompactMirror();
    }
    HAL_FLASH_Lock();
    return saved;
  }

  // Whether a boot would load this record: Init's scan of the journal and
  // staging area run afresh, under a calibration boot can use.
  bool Loads(const RecordData& record) {
    const uint16_t next_record_index = next_record_index_;
    const uint16_t record_slot = record_slot_;
    const uint16_t copy_slot = copy_slot_;
    const uint32_t copy_generation = copy_generation_;
    const uint16_t record_end = record_end_;
    const uint16_t copy_end = copy_end_;
    const uint16_t staged_slot = staged_slot_;
    const uint32_t staged_generation = staged_generation_;
    const uint16_t staged_copy_slot = staged_copy_slot_;
    const uint32_t staged_copy_generation = staged_copy_generation_;
    RecordData* const record_data = record_data_;
    RecordData loaded;
    PersistentData data;
    record_data_ = &loaded;
    LoadStaged();
    const bool loads = LoadRecord() && ReadPersistentData(&data) && \
        !memcmp(&loaded, &record, sizeof(RecordData));
    // Saves go on from the journal as they found it.
    record_data_ = record_data;
    next_record_index_ = next_record_index;
    record_slot_ = record_slot;
    copy_slot_ = copy_slot;
    copy_generation_ = copy_generation;
    record_end_ = record_end;
    copy_end_ = copy_end;
    staged_slot_ = staged_slot;
    staged_generation_ = staged_generation;
    staged_copy_slot_ = staged_copy_slot;
    staged_copy_generation_ = staged_copy_generation;
    return loads;
  }

  // The newest durable State, as a boot under a usable calibration loads it.
  bool ReadState(StateData* state) {
    return NewestState(state);
  }

  // The settings sector was rewritten since the last call.
  bool TakeSectorRewritten() {
    const bool rewritten = sector_rewritten_;
    sector_rewritten_ = false;
    return rewritten;
  }

  // The newest State is a copy: its settings sector rewrite was cut short.
  bool state_pending() {
    StateCopy copy;
    return PendingCopy(&copy);
  }

  // The States end at a word stock can't read and would fault on.
  bool state_unreadable() {
    StateData state;
    const uint16_t index = next_state_chunk_index_;
    return index != REWRITE_NEEDED && \
        chunk_address(index + 1) <= FLASH_STORAGE_LAST && \
        ReadChunk(chunk_address(index), &state) == CHUNK_UNREADABLE;
  }

  // The mirror was rebuilt for the staged record, but slot 1 holds a torn
  // word: only a save compacts it, not each power-up.
  bool staged_slot_torn() {
    StagedRecord staged;
    return StagedWins(&staged) && staged.generation == MirrorGeneration() && \
        !SlotBlank(1);
  }

  // A record save follows the next State save: a rewrite it would have to
  // compact after compacts instead.
  void set_record_follows(bool follows) { record_follows_ = follows; }

  // The newest record or State is only in the staging area, past the frozen
  // buffer.
  bool staging_needed() {
    StagedRecord staged;
    StateCopy copy;
    return StagedWins(&staged) || (PendingCopy(&copy) && CopyStaged());
  }

  // The last State save was refused, in part, for a low supply.
  inline bool supply_refused() const {
    return low_readings_ != save_readings_;
  }

  // Whether Init found a record, of any version.
  inline bool record_found() const { return record_found_; }

  // The record isn't in the mirror's journal where the next save would
  // expect it, or only the settings sector's calibration carries it.
  inline bool record_pending() const {
    return next_record_index_ == REWRITE_NEEDED || \
        (record_found_ && !record_slot_);
  }

  // The mirrored calibration, if it reads clean and passes its checks.
  bool ReadMirror(PersistentData* persistent_data) {
    return ReadCalibration(MIRROR_BASE, persistent_data) == CHUNK_VALID;
  }

  bool RestorePersistentData() {
    recovering_ = true;
    const bool saved = RewriteSector();
    recovering_ = false;
    return saved;
  }

  // A rewrite power-up leaves to the next save. Unlike a restore, it keeps to
  // the profile's lock.
  void DeferRewrite() { rewrite_deferred_ = true; }
  bool rewrite_deferred() { return rewrite_deferred_ && !locked(); }
  void FinishRewrite(bool record_follows) {
    set_record_follows(record_follows);  // One erase for both.
    RewriteSector();
    set_record_follows(false);
  }

  inline bool locked() const {
    return locked_ || (protected_ && !recovering_);
  }

  void Protect(bool protect) { protected_ = protect; }

  inline bool storage_damaged() const { return locked_; }

 private:
  // Read CALI, then STAT records until the first invalid or unreadable record.
  // Never scan past a partial save.
  StorageStatus Load(
      PersistentData* persistent_data,
      StateData* state_data,
      uint16_t* next_index);

  // Scan options forward through valid records and State copies backward
  // through occupied copy slots.
  bool LoadRecord() {
    PersistentData mirror;
    record_slot_ = copy_slot_ = 0;
    copy_generation_ = 0;
    record_end_ = 1;
    copy_end_ = SLOTS + 1;
    next_record_index_ = REWRITE_NEEDED;
    if (ReadCalibration(MIRROR_BASE, &mirror) == CHUNK_VALID) {
      // The copies: the slots from the last down that hold no record.
      RecordData record;
      for (; copy_end_ > 1 && !SlotBlank(copy_end_ - 1) && \
          ReadChunk(record_address(copy_end_ - 1), &record) != CHUNK_VALID;
          --copy_end_) {
        StateCopy copy;
        if (ReadChunk(record_address(copy_end_ - 1), &copy) == CHUNK_VALID && \
            (!copy_slot_ || copy.generation > copy_generation_)) {
          copy_slot_ = copy_end_ - 1;
          copy_generation_ = copy.generation;
        }
      }
      uint16_t next = 0;
      for (; record_end_ < copy_end_ && !SlotBlank(record_end_);
          ++record_end_) {
        if (!next && \
            ReadChunk(record_address(record_end_), &record) == CHUNK_VALID) {
          record_slot_ = record_end_;
        } else if (!next) {
          next = record_end_;
        }
      }
      // A journal the settings sector overrides compacts at the next save,
      // as one with an invalid slot does.
      if (RecordsInMirror()) {
        next_record_index_ = next ? next : record_end_;
      }
    }
    return ReadNewestRecord(record_data_);
  }

  bool SlotBlank(uint16_t index) {
    return Flash::IsBlank(record_address(index), ChunkSize<RecordData>());
  }

  // The mirror's newest record while its journal counts, else a staged one,
  // else the one the settings sector's calibration carries.
  bool ReadNewestRecord(RecordData* record) {
    if (RecordsInMirror() && record_slot_ && \
        ReadChunk(record_address(record_slot_), record) == CHUNK_VALID) {
      return true;
    }
    Trailer trailer;
    StagedRecord staged;
    if (StagedWins(&staged)) {
      *record = staged.record;
      return true;
    }
    return SectorTrailer(&trailer) && ReadCarried(trailer, record);
  }

  // A staged record no rewrite of either sector has followed: its mirror
  // erase was cut short.
  bool StagedWins(StagedRecord* staged) {
    Trailer trailer;
    const uint32_t mirror_generation = MirrorGeneration();
    return staged_slot_ && \
        ReadChunk(staging_address(staged_slot_), staged) == CHUNK_VALID && \
        (staged->generation > mirror_generation || \
            (staged->generation == mirror_generation && !record_slot_)) && \
        (!SectorTrailer(&trailer) || staged->generation > \
            std::max(trailer.generation, trailer.mirror_generation));
  }

  // The newest staged record.
  void LoadStaged() {
    staged_slot_ = staged_copy_slot_ = 0;
    staged_generation_ = staged_copy_generation_ = 0;
    for (uint16_t index = 1; staging_address(index + 1) <= MIRROR_BASE;
        ++index) {
      StagedRecord staged;
      StateCopy copy;
      if (ReadChunk(staging_address(index), &staged) == CHUNK_VALID && \
          staged.generation >= staged_generation_) {
        staged_slot_ = index;
        staged_generation_ = staged.generation;
      } else if (ReadChunk(staging_address(index), &copy) == CHUNK_VALID && \
          copy.generation >= staged_copy_generation_) {
        staged_copy_slot_ = index;
        staged_copy_generation_ = copy.generation;
      }
    }
  }

  // Stages the record in the first blank slot; at an equal generation, past
  // the staged one, as the later slot wins.
  bool Stage(const RecordData& record, uint32_t generation) {
    StagedRecord staged;
    staged.record = record;
    staged.generation = generation;
    uint16_t slot;
    const uint16_t first = generation == staged_generation_ && staged_slot_
        ? staged_slot_ + 1 : 1;
    if (!StageChunk(&staged, &slot, first)) {
      return false;
    }
    staged_slot_ = slot;
    staged_generation_ = generation;
    return true;
  }

  template<typename T>
  bool StageChunk(const T* data, uint16_t* slot, uint16_t first) {
    for (uint16_t index = first; staging_address(index + 1) <= MIRROR_BASE;
        ++index) {
      const uint32_t address = staging_address(index);
      // A slot that refuses a word is passed over: each is read on its own.
      if (Flash::IsBlank(address, ChunkSize<StagedRecord>()) && \
          WriteChunk(address, data)) {
        *slot = index;
        return true;
      }
    }
    return false;
  }

  // Only a current mirror generation counts. An interrupted erase can
  // leave the previous generation or no calibration.
  bool RecordsInMirror() {
    PersistentData mirror;
    Trailer trailer;
    StagedRecord staged;
    return ReadCalibration(MIRROR_BASE, &mirror) == CHUNK_VALID && \
        (!SectorTrailer(&trailer) || \
            MirrorGeneration() >= trailer.mirror_generation) && \
        !StagedWins(&staged);
  }

  // 0 for a mirror this firmware didn't write.
  uint32_t MirrorGeneration() {
    PersistentData mirror;
    Trailer trailer;
    return ReadCalibration(MIRROR_BASE, &mirror, &trailer) == CHUNK_VALID && \
        trailer.marker == MIRROR_MARKER ? trailer.generation : 0;
  }

  // True when settings holds the newest State. Compare generations for
  // marked calibration and the old fingerprint for unmarked calibration.
  bool StateInSector() {
    PersistentData data;
    StateData state;
    StateCopy copy;
    Trailer trailer;
    if (ReadCalibration(chunk_address(0), &data, &trailer) != CHUNK_VALID) {
      // With a copy, the first State must match it and show evidence of a
      // completed rewrite.
      return ReadChunk(chunk_address(1), &state) == CHUNK_VALID && \
          (ReadCopy(&copy) != CHUNK_VALID || \
              (!memcmp(&state, &copy.state, sizeof(StateData)) && \
                  (Checksum(&state, sizeof(StateData)) != copy.first || \
                      SectorStates() > copy.states)));
    }
    const bool marked = trailer.marker == SECTOR_MARKER;
    if (!marked && ReadChunk(chunk_address(1), &state) != CHUNK_VALID) {
      return false;
    }
    if (ReadCopy(&copy) != CHUNK_VALID) {
      return true;
    }
    // Unmarked: the copy's rewrite is pending while the calibration chunk
    // and the first State it replaced are both still there.
    return marked
        ? trailer.generation >= copy.generation
        : CalibrationCrc() != copy.crc || \
            Checksum(&state, sizeof(StateData)) != copy.first;
  }

  // The States in the settings sector, up to the first invalid one.
  uint16_t SectorStates() {
    StateData state;
    uint16_t count = 0;
    while (chunk_address(count + 2) <= FLASH_STORAGE_LAST && \
        ReadChunk(chunk_address(count + 1), &state) == CHUNK_VALID) {
      ++count;
    }
    return count;
  }

  // A copy holds the State: the rewrite it was made for was cut short.
  bool PendingCopy(StateCopy* copy) {
    return ReadCopy(copy) == CHUNK_VALID && !StateInSector();
  }

  // Any State in the settings sector, newest or not, needs a copy first.
  bool SectorHoldsState() {
    Trailer trailer;
    StateData state;
    return SectorTrailer(&trailer) || \
        ReadChunk(chunk_address(1), &state) == CHUNK_VALID;
  }

  // The newest copy is the one staged when the mirror couldn't take it.
  bool CopyStaged() const {
    return staged_copy_slot_ && \
        (!copy_slot_ || staged_copy_generation_ > copy_generation_);
  }

  // The newest copy: the mirror's, or one staged.
  ChunkStatus ReadCopy(StateCopy* copy) {
    if (CopyStaged()) {
      return ReadChunk(staging_address(staged_copy_slot_), copy);
    }
    return copy_slot_
        ? ReadChunk(record_address(copy_slot_), copy)
        : CHUNK_INVALID;
  }

  // The settings sector's trailer, if its calibration is valid and marked.
  bool SectorTrailer(Trailer* trailer) {
    PersistentData data;
    return ReadCalibration(chunk_address(0), &data, trailer) == \
        CHUNK_VALID && trailer->marker == SECTOR_MARKER;
  }

  // The carried record, its reserved bytes 0xff.
  bool ReadCarried(const Trailer& trailer, RecordData* record) const {
    uint8_t bytes[sizeof(RecordData)];
    memset(bytes, 0xff, sizeof(bytes));
    memcpy(bytes, trailer.record, CARRIED_RECORD_SIZE);
    if (Checksum(bytes, sizeof(bytes)) != trailer.record_checksum) {
      return false;
    }
    memcpy(record, bytes, sizeof(RecordData));
    return true;
  }

  void Carry(const RecordData& record, Trailer* trailer) const {
    uint8_t bytes[sizeof(RecordData)];
    memset(bytes, 0xff, sizeof(bytes));
    memcpy(bytes, &record, CARRIED_RECORD_SIZE);
    memcpy(trailer->record, bytes, CARRIED_RECORD_SIZE);
    trailer->record_checksum = Checksum(bytes, sizeof(RecordData));
  }

  // Of the settings sector's whole calibration chunk.
  uint32_t CalibrationCrc() {
    uint32_t words[(sizeof(ChunkHeader) + sizeof(PersistentData)) / 4];
    if (!Flash::Read(FLASH_STORAGE_BASE, words, sizeof(words))) {
      return 0;
    }
    uint32_t crc = 0xffffffff;
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(words);
    for (size_t i = 0; i < sizeof(words); ++i) {
      crc ^= bytes[i];
      for (int bit = 0; bit < 8; ++bit) {
        crc = (crc >> 1) ^ (0xedb88320 & (0 - (crc & 1)));
      }
    }
    return ~crc;
  }

  // Above every generation in flash, so none is ever reused.
  uint32_t NextGeneration() {
    Trailer trailer;
    uint32_t generation = std::max(
        std::max(copy_generation_, staged_generation_),
        std::max(staged_copy_generation_, MirrorGeneration()));
    if (SectorTrailer(&trailer)) {
      generation = std::max(generation,
          std::max(trailer.generation, trailer.mirror_generation));
    }
    return generation + 1;
  }

  // Both calibrations read valid and equal, checked once after each erase,
  // and the mirror's journal counts.
  bool MirrorMatches() {
    if (!mirror_checked_) {
      PersistentData data;
      PersistentData mirror;
      mirror_checked_ = \
          ReadCalibration(chunk_address(0), &data) == CHUNK_VALID && \
          ReadCalibration(MIRROR_BASE, &mirror) == CHUNK_VALID && \
          !memcmp(&data, &mirror, sizeof(PersistentData));
    }
    return mirror_checked_ && RecordsInMirror();
  }

  // The next record would append, also after a rewrite's State copy.
  bool RecordFits() {
    return next_record_index_ + RESERVED_SLOTS + 1 < copy_end_ && \
        SlotBlank(next_record_index_) && \
        SlotBlank(next_record_index_ + 1) && MirrorMatches();
  }

  // Compact only under the settings sector's current usable calibration.
  // After a failure none runs until power-up, or a stuck word erases per save.
  bool CompactMirror() {
    PersistentData data;
    PersistentData sane;
    if (ReadCalibration(chunk_address(0), &data) != CHUNK_VALID || \
        !(Usable(data) || ReadSaneCalibration(&sane)) || \
        memcmp(&data, persistent_data_, sizeof(PersistentData)) || \
        compaction_failed_) {
      next_record_index_ = REWRITE_NEEDED;
      return false;
    }
    const uint32_t readings = low_readings_;
    const bool compacted = WriteMirror(data) && !record_pending();
    if (!compacted) {
      next_record_index_ = REWRITE_NEEDED;
      // A low supply only defers it.
      compaction_failed_ = SupplyHeld(readings);
    }
    return compacted;
  }

  // After the mirror sector is rewritten, the record goes back in slot 1.
  bool AppendFirstRecord() {
    const bool saved = WriteChunk(record_address(1), record_data_);
    next_record_index_ = saved ? 2 : REWRITE_NEEDED;
    record_slot_ = saved ? 1 : 0;
    record_end_ = saved ? 2 : 1;
    return saved;
  }

  bool RewriteSector();

  // Mirror the current calibration before rewriting settings. Keep a
  // usable mirror calibration in settings before replacing the mirror.
  bool MirrorPersistentData() {
    PersistentData mirror;
    PersistentData sane;
    const bool valid = ReadCalibration(MIRROR_BASE, &mirror) == CHUNK_VALID;
    if (valid && \
        !memcmp(&mirror, persistent_data_, sizeof(PersistentData))) {
      return true;
    }
    if (valid && (Usable(mirror) || ReadSaneCalibration(&sane)) && \
        !SectorProtects(mirror) && \
        !WriteSector(mirror, *state_data_, true)) {
      return false;
    }
    return WriteMirror(*persistent_data_);
  }

  // Preserve State before erasing, then write calibration and State.
  // An announced generation excludes stale records from a torn mirror erase.
  bool WriteSector(
      const PersistentData& data,
      const StateData& state,
      bool announce) {
    PersistentData sector;
    const bool compacts = FreeSlots() <= RESERVED_SLOTS || \
        (record_follows_ && !RecordFits());
    if (!announce && compacts && StateInSector() && \
        ReadCalibration(chunk_address(0), &sector) == CHUNK_VALID && \
        !memcmp(&sector, &data, sizeof(PersistentData))) {
      // Only the reserved slots left, or a record that follows would compact:
      // the compaction rewrites this sector first, announcing.
      sector_rewritten_ = false;
      prepared_state_ = &state;
      CompactMirror();
      prepared_state_ = NULL;
      if (sector_rewritten_) {
        return true;
      }
    }
    if (!KeepCarriedRecord(announce)) {
      return false;
    }
    uint32_t generation = NextGeneration();
    StateCopy copy;
    if (PendingCopy(&copy)) {
      generation = copy.generation;  // Completes the rewrite cut short.
    } else if (SectorHoldsState() && !AppendCopy(state, generation)) {
      return false;
    }
    Trailer trailer;
    memset(&trailer, 0xff, sizeof(trailer));
    RecordData record;
    if (ReadNewestRecord(&record)) {
      Carry(record, &trailer);
    }
    trailer.state = state;
    trailer.generation = generation;
    // A mirror erase cut short stays unannounced: its old records never
    // count again.
    trailer.mirror_generation = announce || !RecordsInMirror()
        ? NextGeneration()
        : MirrorGeneration();
    trailer.marker = SECTOR_MARKER;
    next_state_chunk_index_ = REWRITE_NEEDED;
    const uint32_t readings = low_readings_;
    const bool written = WriteCalibration(
        sector_index, FLASH_STORAGE_BASE, data, trailer);
    if (!written || !WriteChunk(chunk_address(1), &state)) {
      // A word refused by the last rewrite too never programs: no more
      // rewrites until power-up. The State stays carried or copied.
      const bool held = SupplyHeld(readings);
      sector_failed_ = rewrite_failed_ && held;
      rewrite_failed_ = rewrite_failed_ || held;
      if (written && held) {
        refused_state_chunk_index_ = 1;  // The trailer holds it (#488).
      }
      return false;
    }
    rewrite_failed_ = false;
    next_state_chunk_index_ = 2;
    sector_rewritten_ = true;
    if (rewrite_deferred_) {
      rewrite_deferred_ = false;
      refused_state_chunk_index_ = REWRITE_NEEDED;  // Slot 1 took it now.
    }
    return true;
  }

  // The newest durable State: the settings sector's, or a copy's.
  bool NewestState(StateData* state) {
    StateCopy copy;
    Trailer trailer;
    if (!StateInSector() && ReadCopy(&copy) == CHUNK_VALID) {
      *state = copy.state;
      return true;
    }
    bool found = false;
    for (uint16_t index = 1;
        chunk_address(index + 1) <= FLASH_STORAGE_LAST; ++index) {
      if (ReadChunk(chunk_address(index), state) != CHUNK_VALID) {
        break;
      }
      found = true;
    }
    if (!found && SectorTrailer(&trailer)) {
      *state = trailer.state;
      found = true;
    }
    return found;
  }

  // Before this sector's erase, a record only its calibration carries goes
  // to the mirror's journal or, failing that, to the staging area.
  bool KeepCarriedRecord(bool announce) {
    RecordData record;
    Trailer trailer;
    StagedRecord staged;
    if ((RecordsInMirror() && record_slot_) || StagedWins(&staged) || \
        !SectorTrailer(&trailer) || !ReadCarried(trailer, &record)) {
      return true;
    }
    if (RecordsInMirror() && AppendRecord(record)) {
      return true;
    }
    if (!announce && RecordsInMirror() && !compaction_failed_) {
      const uint32_t readings = low_readings_;
      if (RewriteMirror()) {
        return true;
      }
      compaction_failed_ = SupplyHeld(readings);
    }
    return Stage(record, NextGeneration());
  }

  // Free slots between the records and the copies.
  uint16_t FreeSlots() const {
    return copy_end_ > record_end_ ? copy_end_ - record_end_ : 0;
  }

  // Appends a State copy below the last, in a reserved slot if need be.
  bool AppendCopy(const StateData& state, uint32_t generation) {
    PersistentData mirror;
    StateCopy copy;
    copy.state = state;
    copy.generation = generation;
    copy.crc = CalibrationCrc();
    StateData first;
    copy.first = ReadChunk(chunk_address(1), &first) == CHUNK_VALID
        ? Checksum(&first, sizeof(StateData))
        : 0;
    copy.states = SectorStates();
    const uint16_t slot = copy_end_ - 1;
    if (FreeSlots() && \
        ReadCalibration(MIRROR_BASE, &mirror) == CHUNK_VALID) {
      const bool written = WriteChunk(record_address(slot), &copy);
      if (written || !SlotBlank(slot)) {
        copy_end_ = slot;  // Past a torn slot too.
      }
      if (written) {
        copy_slot_ = slot;
        copy_generation_ = generation;
        return true;
      }
    }
    // The mirror can't take it: staged instead.
    uint16_t staged;
    if (!StageChunk(&copy, &staged, 1)) {
      return false;
    }
    staged_copy_slot_ = staged;
    staged_copy_generation_ = generation;
    return true;
  }

  // Appends a record above the last, if no invalid slot comes before.
  bool AppendRecord(const RecordData& record) {
    PersistentData mirror;
    if (!FreeSlots() || record_slot_ + 1 != record_end_ || \
        ReadCalibration(MIRROR_BASE, &mirror) != CHUNK_VALID || \
        !WriteChunk(record_address(record_end_), &record)) {
      next_record_index_ = REWRITE_NEEDED;
      return false;
    }
    record_slot_ = record_end_++;
    next_record_index_ = record_end_;
    return true;
  }

  // Rewrites the mirror sector with its own calibration, while the settings
  // sector holds a usable one that can protect it.
  bool RewriteMirror() {
    PersistentData mirror;
    return ReadCalibration(MIRROR_BASE, &mirror) == CHUNK_VALID && \
        SectorProtects(mirror) && \
        WriteMirror(mirror) && !record_pending();
  }

  // Preserve options and State held only in the mirror before erasing it.
  // Then write the calibration and append the current options.
  bool WriteMirror(const PersistentData& data) {
    if (mirror_failed_) {
      return false;  // Not again until power-up.
    }
    PersistentData mirror;
    StateCopy copy;
    const bool valid = ReadCalibration(MIRROR_BASE, &mirror) == CHUNK_VALID;
    const bool records = valid && RecordsInMirror() && record_slot_;
    const bool state = valid && PendingCopy(&copy) && !CopyStaged();
    bool staged = false;
    if (records || state) {
      // Erase settings only with equal mirror calibration or a newer one
      // left by interrupted recalibration. Stock calibration is generation 0.
      PersistentData sector;
      PersistentData sane;
      Trailer trailer;
      Trailer mirror_trailer;
      ReadCalibration(MIRROR_BASE, &mirror, &mirror_trailer);
      const bool safe =
          ReadCalibration(chunk_address(0), &sector, &trailer) == CHUNK_VALID &&
          ((Usable(sector) && Usable(mirror) &&
              (sector.SameCalibration(mirror) || (state &&
                  mirror_trailer.marker == MIRROR_MARKER &&
                  mirror_trailer.generation > trailer.generation))) ||
              ReadSaneCalibration(&sane));
      if (safe) {
        // The durable State, unless a rewrite asked for this one.
        StateData state = prepared_state_ ? *prepared_state_ : *state_data_;
        if (!prepared_state_) {
          NewestState(&state);
        }
        if (!WriteSector(sector, state, true)) {
          return false;
        }
      } else if (state) {
        return false;  // The State would have no copy.
      } else {
        // The calibrations differ (a stock recalibration, or one cut
        // short): the record is staged, then the mirror is erased first.
        RecordData record;
        staged = ReadNewestRecord(&record) && \
            Stage(record, NextGeneration());
        if (!staged) {
          return false;
        }
      }
    }
    // A staged record stays the newest until this rewrite's first record.
    StagedRecord staged_record;
    Trailer trailer;
    memset(&trailer, 0xff, sizeof(trailer));
    trailer.generation = staged ? staged_generation_
        : (StagedWins(&staged_record) ? staged_record.generation
            : NextGeneration());
    trailer.marker = MIRROR_MARKER;
    const uint32_t readings = low_readings_;
    if (!WriteCalibration(
            mirror_sector_index, MIRROR_BASE, data, trailer)) {
      mirror_failed_ = SupplyHeld(readings);
      return false;
    }
    // Calibration first: the record may stay in RAM, or staged if it was.
    if (!AppendFirstRecord() && staged) {
      Stage(*record_data_, staged_generation_);
    }
    return true;
  }

  // Erases a sector and leaves a verified copy of the calibration at its
  // base, with Drizzlet's trailer in its padding.
  bool WriteCalibration(
      uint32_t index,
      uint32_t address,
      const PersistentData& data,
      const Trailer& trailer);

  // A calibration chunk, its padding cleared; the trailer is returned apart.
  ChunkStatus ReadCalibration(
      uint32_t address,
      PersistentData* data,
      Trailer* trailer = NULL) {
    PersistentData raw;
    const ChunkStatus status = ReadChunk(address, &raw);
    if (trailer) {
      memset(trailer, 0, sizeof(Trailer));
    }
    if (status == CHUNK_VALID) {
      if (trailer) {
        memcpy(trailer, raw.padding, sizeof(Trailer));
      }
      memset(raw.padding, 0, sizeof(raw.padding));
      *data = raw;
    }
    return status;
  }

  bool Usable(const PersistentData& data) const {
    return !check_ || check_(data, *reference_);
  }

  // Stock and the tuneup leave the padding zero; Drizzlet marks its trailer.
  bool KnownPadding(const Trailer& trailer) const {
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&trailer);
    size_t zeros = 0;
    while (zeros < sizeof(Trailer) && !bytes[zeros]) {
      ++zeros;
    }
    return zeros == sizeof(Trailer) || trailer.marker == SECTOR_MARKER || \
        trailer.marker == MIRROR_MARKER;
  }

  // Factory values cannot protect the only measured calibration.
  bool SectorProtects(const PersistentData& mirror) {
    PersistentData data;
    PersistentData sane;
    return ReadCalibration(chunk_address(0), &data) == CHUNK_VALID &&
        (Usable(data)
            ? !reference_ || !data.SameCalibration(*reference_) ||
                mirror.SameCalibration(*reference_)
            : ReadSaneCalibration(&sane));
  }

  bool EraseSector(uint32_t index, uint32_t address);

  // Reads a whole chunk in one masked read.
  template<typename T>
  inline ChunkStatus ReadChunk(uint32_t address, T* data) {
    return ReadData(address, T::tag, sizeof(T), data);
  }

  // One copy of the masked read and checks, for every record type.
  ChunkStatus ReadData(
      uint32_t address,
      uint32_t tag,
      size_t size,
      void* data);

  // Programs the chunk only onto blank flash, and checks it reads back.
  template<typename T>
  bool WriteChunk(uint32_t flash_address, const T* data);

  bool ProgramWord(uint32_t address, const uint8_t* buffer);

  // Counts low readings: a save or write that met one was refused for it.
  bool SupplyLow() {
    const bool low = Flash::SupplyLow();
    low_readings_ += low;
    return low;
  }

  // No low reading since readings, nor now: a failure is the flash's own.
  bool SupplyHeld(uint32_t readings) {
    return low_readings_ == readings && !SupplyLow();
  }

  void ClearErrors() const {
    __HAL_FLASH_CLEAR_FLAG(sector_index < 8
        ? FLASH_FLAG_ALL_ERRORS_BANK1
        : FLASH_FLAG_ALL_ERRORS_BANK2);
  }

  template<typename T>
  inline size_t ChunkSize() {
    return (sizeof(ChunkHeader) + sizeof(T) + BLOCK_SIZE - 1) & \
        ~(BLOCK_SIZE - 1);
  }

  uint32_t chunk_address(size_t index) {
    if (index == 0) {
      return FLASH_STORAGE_BASE;
    } else {
      return FLASH_STORAGE_BASE + ChunkSize<PersistentData>() + \
          ChunkSize<StateData>() * (index - 1);
    }
  }

  size_t staging_address(size_t index) {
    return STAGING_BASE + ChunkSize<StagedRecord>() * (index - 1);
  }

  // Slot 1 follows the mirrored calibration.
  size_t record_address(size_t index) {
    return MIRROR_BASE + ChunkSize<PersistentData>() + \
        ChunkSize<RecordData>() * (index - 1);
  }

  uint16_t Checksum(const void* data, size_t size) const {
    uint16_t sum = 0;
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    while (size--) {
      sum += *bytes++;
    }
    return sum ^ 0xffff;
  }

  enum {
    // Past the end of the sector: the next save rewrites it.
    REWRITE_NEEDED = 0xffff
  };

  PersistentData* persistent_data_;
  StateData* state_data_;
  RecordData* record_data_;
  uint16_t next_state_chunk_index_;
  uint16_t refused_state_chunk_index_;
  uint16_t next_record_index_;
  // The mirror's newest record and newest State copy, 0 for none.
  uint16_t record_slot_;
  uint16_t copy_slot_;
  uint32_t copy_generation_;
  // The first slot after the records, and the first copy's slot.
  uint16_t record_end_;
  uint16_t copy_end_;
  uint16_t staged_slot_;
  uint32_t staged_generation_;
  uint16_t staged_copy_slot_;
  uint32_t staged_copy_generation_;
  bool record_found_;
  // Set by each completed rewrite of the settings sector.
  bool sector_rewritten_;
  // One power-up left to the next save.
  bool rewrite_deferred_;
  // The State a rewrite asked its compaction to write first.
  const StateData* prepared_state_;
  // A record save follows this State save.
  bool record_follows_;
  // Both calibrations read equal since the last erase.
  bool mirror_checked_;
  // A compaction failed since power-up; the record stays in RAM.
  bool compaction_failed_;
  // The journal slot whose last append failed, 0 for none.
  uint16_t failed_slot_;
  // The last rewrite failed; then the one before it too.
  bool rewrite_failed_;
  bool sector_failed_;
  // The mirror sector's calibration failed since power-up.
  bool mirror_failed_;
  // Low supply readings since power-up, and at the last State save's start.
  uint32_t low_readings_;
  uint32_t save_readings_;
  // Damaged storage found at power-up: nothing is erased or programmed
  // until a repair succeeds.
  bool locked_;
  bool protected_;
  bool recovering_;
  CalibrationCheck check_;
  CalibrationCheck sane_;
  const PersistentData* reference_;

  DISALLOW_COPY_AND_ASSIGN(ChunkStorage);
};

template<
    uint32_t sector_index,
    uint32_t mirror_sector_index,
    typename PersistentData,
    typename StateData,
    typename RecordData>
StorageStatus ChunkStorage<sector_index, mirror_sector_index,
    PersistentData, StateData, RecordData>::Load(
    PersistentData* persistent_data,
    StateData* state_data,
    uint16_t* next_index) {
  *next_index = REWRITE_NEEDED;
  const ChunkStatus calibration = ReadCalibration(
      chunk_address(0), persistent_data);
  if (calibration == CHUNK_INVALID && Flash::IsBlank(
          FLASH_STORAGE_BASE, FLASH_STORAGE_LAST - FLASH_STORAGE_BASE)) {
    // Erased, then the power went: the mirror holds the calibration.
    const ChunkStatus mirror = ReadCalibration(MIRROR_BASE, persistent_data);
    if (mirror == CHUNK_VALID) {
      return STORAGE_RESTORED;
    }
    // A mirror that isn't blank may have been the only copy left.
    return mirror == CHUNK_INVALID && \
        Flash::IsBlank(MIRROR_BASE, MIRROR_LAST - MIRROR_BASE)
        ? STORAGE_NEW
        : STORAGE_DAMAGED;
  }

  uint16_t index = 1;
  for (; chunk_address(index + 1) <= FLASH_STORAGE_LAST; ++index) {
    if (ReadChunk(chunk_address(index), state_data) != CHUNK_VALID) {
      break;
    }
  }
  if (calibration != CHUNK_VALID) {
    return STORAGE_CALIBRATION_LOST;
  } else if (index == 1) {
    // Rewritten, then the power went before the first state.
    return STORAGE_RESTORED;
  }
  *next_index = index;
  return STORAGE_OK;
}

template<
    uint32_t sector_index,
    uint32_t mirror_sector_index,
    typename PersistentData,
    typename StateData,
    typename RecordData>
bool ChunkStorage<sector_index, mirror_sector_index,
    PersistentData, StateData, RecordData>::ReadSaneCalibration(
    PersistentData* data) {
  PersistentData mirror;
  Trailer trailer;
  const bool mirrored = ReadCalibration(
      MIRROR_BASE, &mirror, &trailer) == CHUNK_VALID;
  if (mirrored && !KnownPadding(trailer)) {
    return false;
  }
  if (ReadCalibration(chunk_address(0), data) != CHUNK_VALID) {
    if (!mirrored) {
      return false;
    }
    *data = mirror;
  } else if (mirrored && memcmp(&mirror, data, sizeof(PersistentData))) {
    return false;
  }
  return sane_ && sane_(*data, *reference_) && !Usable(*data);
}

template<
    uint32_t sector_index,
    uint32_t mirror_sector_index,
    typename PersistentData,
    typename StateData,
    typename RecordData>
bool ChunkStorage<sector_index, mirror_sector_index,
    PersistentData, StateData, RecordData>::RewriteSector() {
  if (sector_failed_) {
    return false;  // Kept in RAM until power-up.
  }
  // A calibration out of range never replaces a stored one: that one stays.
  if (!Usable(*persistent_data_)) {
    PersistentData data;
    if ((ReadCalibration(chunk_address(0), &data) != CHUNK_VALID ||
            !Usable(data)) &&
        (ReadCalibration(MIRROR_BASE, &data) != CHUNK_VALID ||
            !Usable(data)) &&
        !ReadSaneCalibration(&data)) {
      return false;
    }
    *persistent_data_ = data;
  }
  HAL_FLASH_Unlock();
  if (MirrorPersistentData() && \
      WriteSector(*persistent_data_, *state_data_, false)) {
    next_state_chunk_index_ = 2;
  } else {
    // Settings stay in RAM; the next save tries the whole sector again.
    next_state_chunk_index_ = REWRITE_NEEDED;
  }
  HAL_FLASH_Lock();
  return next_state_chunk_index_ == 2;
}

template<
    uint32_t sector_index,
    uint32_t mirror_sector_index,
    typename PersistentData,
    typename StateData,
    typename RecordData>
bool ChunkStorage<sector_index, mirror_sector_index,
    PersistentData, StateData, RecordData>::WriteCalibration(
    uint32_t index,
    uint32_t address,
    const PersistentData& data,
    const Trailer& trailer) {
  PersistentData chunk = data;
  memcpy(chunk.padding, &trailer, sizeof(Trailer));
  PersistentData copy;
  return EraseSector(index, address) && \
      WriteChunk(address, &chunk) && \
      ReadChunk(address, &copy) == CHUNK_VALID && \
      !memcmp(&copy, &chunk, sizeof(PersistentData));
}

template<
    uint32_t sector_index,
    uint32_t mirror_sector_index,
    typename PersistentData,
    typename StateData,
    typename RecordData>
bool ChunkStorage<sector_index, mirror_sector_index,
    PersistentData, StateData, RecordData>::EraseSector(
    uint32_t index,
    uint32_t address) {
  if (locked()) {
    return false;
  }
  for (int attempt = 0; attempt < kFlashAttempts; ++attempt) {
    if (SupplyLow()) {
      return false;
    }
    ClearErrors();
    FLASH_EraseInitTypeDef erase_params;
    erase_params.TypeErase = FLASH_TYPEERASE_SECTORS;
    erase_params.Banks = (index < 8) ? FLASH_BANK_1 : FLASH_BANK_2;
    erase_params.Sector = index % 8;  // Within its bank.
    erase_params.NbSectors = 1;
    erase_params.VoltageRange = FLASH_VOLTAGE_RANGE_4;

    uint32_t sector_error;
    mirror_checked_ = false;
    if (index == mirror_sector_index) {
      next_record_index_ = REWRITE_NEEDED;
      record_slot_ = copy_slot_ = 0;
      record_end_ = 1;
      copy_end_ = SLOTS + 1;
    }
    if (HAL_FLASHEx_Erase(&erase_params, &sector_error) == HAL_OK) {
      // The D-cache may still hold the records read before the erase.
      const size_t size = FLASH_STORAGE_LAST - FLASH_STORAGE_BASE;
      SCB_InvalidateDCache_by_Addr((uint32_t*)(address), size);
      if (Flash::IsBlank(address, size)) {
        return true;
      }
    }
  }
  return false;
}

template<
    uint32_t sector_index,
    uint32_t mirror_sector_index,
    typename PersistentData,
    typename StateData,
    typename RecordData>
typename ChunkStorage<sector_index, mirror_sector_index,
    PersistentData, StateData, RecordData>::ChunkStatus
ChunkStorage<sector_index, mirror_sector_index,
    PersistentData, StateData, RecordData>::ReadData(
    uint32_t address,
    uint32_t tag,
    size_t size,
    void* data) {
  // Large enough for the calibration, the largest record.
  uint32_t words[(sizeof(ChunkHeader) + sizeof(PersistentData) + 3) / 4];
  ChunkHeader h;
  if (sizeof(h) + size > sizeof(words) || \
      !Flash::Read(address, words, sizeof(h) + size)) {
    return CHUNK_UNREADABLE;
  }
  const uint8_t* bytes = reinterpret_cast<const uint8_t*>(words);
  memcpy(&h, bytes, sizeof(h));
  if (h.tag == tag &&
      h.size == size &&
      Checksum(&bytes[sizeof(h)], size) == h.checksum) {
    memcpy(data, &bytes[sizeof(h)], size);
    return CHUNK_VALID;
  } else {
    return CHUNK_INVALID;
  }
}

template<
    uint32_t sector_index,
    uint32_t mirror_sector_index,
    typename PersistentData,
    typename StateData,
    typename RecordData>
template<typename T>
bool ChunkStorage<sector_index, mirror_sector_index,
    PersistentData, StateData, RecordData>::WriteChunk(
    uint32_t flash_address,
    const T* data) {
  ChunkHeader h;
  h.tag = T::tag;
  h.size = sizeof(T);
  h.checksum = Checksum(data, sizeof(T));

  size_t num_flash_words = ChunkSize<T>() / BLOCK_SIZE;

  size_t data_size = sizeof(T);
  const uint8_t* data_source = (const uint8_t*)(data);

  for (size_t i = 0; i < num_flash_words; ++i) {
    size_t header_size = i == 0 ? sizeof(ChunkHeader) : 0;
    size_t size = std::min(data_size, BLOCK_SIZE - header_size);

    uint8_t buffer[BLOCK_SIZE];
    memset(buffer, 0xff, sizeof(buffer));
    memcpy(&buffer[0], &h, header_size);
    memcpy(&buffer[header_size], data_source, size);

    if (!ProgramWord(flash_address, &buffer[0])) {
      return false;
    }

    data_size -= size;
    data_source += size;
    flash_address += BLOCK_SIZE;
  }
  return true;
}

template<
    uint32_t sector_index,
    uint32_t mirror_sector_index,
    typename PersistentData,
    typename StateData,
    typename RecordData>
bool ChunkStorage<sector_index, mirror_sector_index,
    PersistentData, StateData, RecordData>::ProgramWord(
    uint32_t address,
    const uint8_t* buffer) {
  if (locked()) {
    return false;
  }
  for (int attempt = 0; attempt < kFlashAttempts; ++attempt) {
    if (!Flash::IsBlank(address, BLOCK_SIZE)) {
      return false;
    }
    if (SupplyLow()) {
      return false;
    }
    ClearErrors();
    if (HAL_FLASH_Program(
            FLASH_TYPEPROGRAM_FLASHWORD,
            address,
            (uint64_t)(&buffer[0])) == HAL_OK) {
      uint32_t written[BLOCK_SIZE / 4];
      return Flash::Read(address, written, BLOCK_SIZE) && \
          !memcmp(written, buffer, BLOCK_SIZE);
    }
  }
  return false;
}

}  // namespace beads

#endif  // BEADS_SETTINGS_STORAGE_H_
