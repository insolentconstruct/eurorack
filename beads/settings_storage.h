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
// calibration means; Lock stops all writes to bank 2 until a repair.
//
// A sector whose rewrite fails waits until power-up. Low supply still retries.
// An owned mirror keeps taking State copies if the settings sector failed.
//
// The mirror also takes a copy of the State before each erase of the sector,
// in the sector's own State slots, so a cut there doesn't reset the State. A
// cleared word after the copy retires it once the sector holds the State
// again; torn slots after it are passed over. Stock never reads the mirror.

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
    typename StateData>
class ChunkStorage {
 private:
  struct ChunkHeader {
    uint32_t tag;
    uint16_t size;
    uint16_t checksum;
  };

  enum {
    FLASH_STORAGE_BASE = stmlib::Sector<sector_index>::start,
    FLASH_STORAGE_LAST = stmlib::Sector<sector_index + 1>::start,
    MIRROR_BASE = stmlib::Sector<mirror_sector_index>::start,
    MIRROR_LAST = stmlib::Sector<mirror_sector_index + 1>::start,
  };

  enum {
    BLOCK_SIZE = 32,  // Must be a power of 2!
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

  ChunkStorage() : check_(NULL), sane_(NULL), reference_(NULL) { }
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

  // Loads the latest saved data. A new module's blank sector is written;
  // anything else is left for the caller to write once it has chosen the
  // calibration.
  StorageStatus Init(PersistentData* persistent_data, StateData* state_data) {
    persistent_data_ = persistent_data;
    state_data_ = state_data;
    locked_ = false;
    supply_refused_ = false;
    sector_failed_ = false;
    mirror_failed_ = false;

    const StorageStatus status = Load(
        persistent_data, state_data, &next_state_chunk_index_);
    if (status == STORAGE_NEW) {
      RewriteSector(false, false);
    }
    return status;
  }

  // Damaged storage: nothing is erased or programmed until Repair.
  void Lock() {
    locked_ = true;
    next_state_chunk_index_ = REWRITE_NEEDED;
  }

  void Recover(PersistentData* persistent_data, StateData* state_data) {
    persistent_data_ = persistent_data;
    state_data_ = state_data;
    ReadChunk(chunk_address(0), persistent_data_);
    RewriteSector(false, false);
  }

  // Rewrites a damaged sector from RAM, past the lock, and checks that it
  // loads back as written. Writes stay locked if it fails.
  bool Repair() {
    locked_ = false;
    const bool saved = RewriteSector(false, true);
    PersistentData persistent_data;
    StateData state_data;
    uint16_t next_index;
    locked_ = !saved || \
        Load(&persistent_data, &state_data, &next_index) != STORAGE_OK || \
        next_index != 2 || \
        memcmp(&persistent_data, persistent_data_, sizeof(PersistentData)) || \
        memcmp(&state_data, state_data_, sizeof(StateData)) || \
        !Flash::IsBlank(
            chunk_address(2), FLASH_STORAGE_LAST - chunk_address(2));
    if (locked_) {
      next_state_chunk_index_ = REWRITE_NEEDED;
    }
    return !locked_;
  }

  bool SaveState() {
    supply_refused_ = Flash::SupplyLow();
    if (supply_refused_) {
      return false;  // Kept in RAM; the next save writes it.
    }
    const uint32_t address = chunk_address(next_state_chunk_index_);
    const size_t size = ChunkSize<StateData>();
    // Compact if the slot after the gap is not safely blank.
    if (address + size > FLASH_STORAGE_LAST ||
        (mirror_failed_ && !SectorCurrent()) ||
        (address + 2 * size <= FLASH_STORAGE_LAST &&
            !Flash::IsBlank(address + size, size))) {
      return RewriteSector(false, false);
    } else {
      HAL_FLASH_Unlock();
      if (WriteChunk(address, state_data_)) {
        next_state_chunk_index_++;
        HAL_FLASH_Lock();
        return true;
      } else {
        // The next free chunk can't take the record: start the sector over.
        HAL_FLASH_Lock();
        return RewriteSector(false, false);
      }
    }
  }

  bool SavePersistentData() {
    return RewriteSector(false, false);
  }

  // Rewrites the sector only once the mirror holds a copy of the State.
  bool RewriteKeepingState() {
    return RewriteSector(true, false);
  }

  bool ReadCalibration(PersistentData* persistent_data) {
    return ReadChunk(chunk_address(0), persistent_data) == CHUNK_VALID;
  }

  bool Usable(const PersistentData& data) const {
    return !check_ || check_(data, *reference_);
  }

  // The mirrored calibration, if it reads clean and passes its checks.
  bool ReadMirror(PersistentData* persistent_data) {
    return ReadChunk(MIRROR_BASE, persistent_data) == CHUNK_VALID;
  }

  // A calibration that is sane, not usable: the sector's, if the mirror holds
  // none or the same record; the mirror's, if the sector's is lost.
  bool ReadSaneCalibration(PersistentData* persistent_data) {
    PersistentData mirror;
    const bool mirrored = ReadMirror(&mirror);
    if (!ReadCalibration(persistent_data)) {
      if (!mirrored) {
        return false;
      }
      *persistent_data = mirror;
    } else if (mirrored && \
        !SameStoredCalibration(mirror, *persistent_data)) {
      return false;
    }
    return Sane(*persistent_data) && !Usable(*persistent_data);
  }

  inline bool locked() const { return locked_; }

  // The last State save was refused, in part, for a low supply.
  inline bool supply_refused() const { return supply_refused_; }

  // Once the sector holds the State, a live copy in the mirror is retired
  // with a cleared word, so another firmware's later cut can't revive it.
  // While the sector's rewrite is deferred, only where its copy would fit.
  void RetireMirrorState(bool deferred) {
    StateData copy;
    uint16_t slot;
    if (ReadMirrorState(&copy, &slot) && \
        mirror_address(slot + 1) <= MIRROR_LAST && \
        (!deferred || CopyFits(slot)) && !ForeignMirror()) {
      const uint8_t retired[BLOCK_SIZE] = { 0 };
      HAL_FLASH_Unlock();
      ProgramWord(mirror_address(slot), retired);
      HAL_FLASH_Lock();
    }
  }

  // The States end at a word stock can't read and would fault on.
  bool state_unreadable() {
    StateData state;
    const uint16_t index = next_state_chunk_index_;
    return index != REWRITE_NEEDED && \
        chunk_address(index + 1) <= FLASH_STORAGE_LAST && \
        ReadChunk(chunk_address(index), &state) == CHUNK_UNREADABLE;
  }

 private:
  // Reads the sector as stmlib's loader does: the calibration, then the
  // states up to the first one that fails its checks or can't be read, as
  // an interrupted save leaves it. Nothing past that one is read.
  StorageStatus Load(
      PersistentData* persistent_data,
      StateData* state_data,
      uint16_t* next_index) {
    *next_index = REWRITE_NEEDED;
    const ChunkStatus calibration = ReadChunk(
        chunk_address(0), persistent_data);
    if (calibration == CHUNK_INVALID && Flash::IsBlank(
            FLASH_STORAGE_BASE, FLASH_STORAGE_LAST - FLASH_STORAGE_BASE)) {
      // Erased, then the power went: the mirror holds the calibration.
      const ChunkStatus mirror = ReadChunk(MIRROR_BASE, persistent_data);
      if (mirror == CHUNK_VALID) {
        // An unmarked Drizzlet journal can also contain an old Tuneup STAT.
        if (!DrizzletMirrorTrailer(*persistent_data)) {
          uint16_t slot;
          ReadMirrorState(state_data, &slot);
        }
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
    PersistentData mirror;
    if (index == 1 && ReadChunk(MIRROR_BASE, &mirror) == CHUNK_VALID && \
        (calibration != CHUNK_VALID || \
            mirror.SameCalibration(*persistent_data)) && \
        !DrizzletMirrorTrailer(mirror)) {
      // No State survived the sector's rewrite: the mirror's copy did.
      uint16_t slot;
      ReadMirrorState(state_data, &slot);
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

  bool RewriteSector(bool keep_state, bool reset_calibration) {
    if (!Sane(*persistent_data_)) {
      return false;
    }
    bool refused = supply_refused_;
    const bool mirror_failed = mirror_failed_;
    supply_refused_ = false;  // Only this rewrite's refusals count below.
    HAL_FLASH_Unlock();
    bool mirror_read_only;
    bool saved = MirrorPersistentData(
        &mirror_read_only, reset_calibration);
    if (saved) {
      bool copied = false;
      if (!mirror_read_only) {
        StateData copy;
        uint16_t slot;
        ReadMirrorState(&copy, &slot);
        copied = CopyFits(slot) && WriteChunk(mirror_address(slot), state_data_);
      }
      if (!keep_state) {
        // A refused copy doesn't excuse a failed settings rewrite.
        refused = refused || supply_refused_;
        supply_refused_ = false;
      }
      // Without a copy a cut can lose the State, as on stock.
      const bool can_rewrite = copied || !keep_state || mirror_read_only;
      saved = can_rewrite && \
          EraseSector(sector_index, FLASH_STORAGE_BASE) &&
          WriteChunk(chunk_address(0), persistent_data_) &&
          WriteChunk(chunk_address(1), state_data_);
      if (saved) {
        if (!mirror_read_only) {
          RetireMirrorState(false);
        }
      } else if (can_rewrite) {
        SetFailed(sector_index);
      }
    }
    if (saved) {
      next_state_chunk_index_ = 2;
    } else if (!mirror_failed_) {
      // A failed mirror leaves the sector's free slots in use.
      next_state_chunk_index_ = REWRITE_NEEDED;
    } else if (!mirror_failed && next_state_chunk_index_ == REWRITE_NEEDED) {
      // An earlier refusal lost track of them: look again, as at power-up.
      PersistentData data;
      StateData state;
      Load(&data, &state, &next_state_chunk_index_);
    }
    supply_refused_ = supply_refused_ || refused;
    HAL_FLASH_Lock();
    return saved;
  }

  // Leaves a verified copy of the calibration about to be written in the
  // mirror sector; only writes it if it is missing or different. A sane
  // mirror is only erased while the sector holds a calibration as good: if
  // it doesn't, the mirror's is copied there first.
  bool MirrorPersistentData(bool* mirror_read_only, bool reset_calibration) {
    PersistentData mirror;
    const bool valid = ReadChunk(MIRROR_BASE, &mirror) == CHUNK_VALID;
    *mirror_read_only = false;
    if (valid && SameStoredCalibration(mirror, *persistent_data_)) {
      *mirror_read_only = mirror_failed_ || ForeignMirror(&mirror);
      return true;
    }
    if (sector_failed_ || mirror_failed_) {
      return false;
    }
    if (valid && Sane(mirror)) {
      // Stock may have written factory values after an interrupted erase.
      if (!reset_calibration && reference_ &&
          persistent_data_->SameCalibration(*reference_) && !Usable(mirror)) {
        *mirror_read_only = true;
        return true;
      }
      if (!SectorUsable(mirror)) {
        return false;
      }
    }
    mirror = *persistent_data_;
    if (DrizzletMirrorTrailer(mirror)) {
      memset(mirror.padding, 0, sizeof(mirror.padding));
    }
    return WriteCalibration(mirror_sector_index, MIRROR_BASE, mirror);
  }

  static bool DrizzletTrailer(const PersistentData& data) {
    const uint8_t* padding = data.padding;
    const uint16_t marker = padding[64] | (padding[65] << 8);
    if (marker != 0x5341 && marker != 0x424d) {  // AS or MB.
      return false;
    }
    for (size_t i = 66; i < sizeof(data.padding); ++i) {
      if (padding[i] != 0xff) {
        return false;
      }
    }
    return true;
  }

  static bool DrizzletMirrorTrailer(const PersistentData& data) {
    return data.padding[64] == 0x4d && DrizzletTrailer(data);  // MB.
  }

  static bool KnownPadding(const PersistentData& data) {
    const uint8_t zero[sizeof(data.padding)] = { 0 };
    return !memcmp(data.padding, zero, sizeof(zero)) || DrizzletTrailer(data);
  }

  // Both records have already passed the chunk checksum.
  static bool SameStoredCalibration(
      const PersistentData& a, const PersistentData& b) {
    return !memcmp(&a, &b, sizeof(PersistentData)) || \
        (a.SameCalibration(b) && KnownPadding(a) && KnownPadding(b));
  }

  bool ForeignMirror() {
    PersistentData mirror;
    return ForeignMirror(ReadMirror(&mirror) ? &mirror : NULL);
  }

  bool ForeignMirror(const PersistentData* mirror) {
    if (mirror && DrizzletMirrorTrailer(*mirror)) {
      return true;
    }
    // An unmarked mirror may also hold Drizzlet's options or State copies.
    for (uint32_t address = mirror_address(1); address + 64 <= MIRROR_LAST;
        address += 64) {
      uint32_t tag;
      if (Flash::Read(address, &tag, sizeof(tag)) &&
          (tag == 0x4c5a5244 || tag == 0x59504353)) {  // DRZL or SCPY.
        return true;
      }
    }
    return false;
  }

  // Erases a sector and leaves a verified copy of the calibration at its base.
  bool WriteCalibration(
      uint32_t index,
      uint32_t address,
      const PersistentData& data) {
    PersistentData copy;
    const bool written = EraseSector(index, address) && \
        WriteChunk(address, &data) && \
        ReadChunk(address, &copy) == CHUNK_VALID && \
        !memcmp(&copy, &data, sizeof(PersistentData));
    if (!written) {
      SetFailed(index);
    }
    return written;
  }

  // Unless the supply is why, the sector isn't erased again until power-up.
  void SetFailed(uint32_t index) {
    supply_refused_ = supply_refused_ || Flash::SupplyLow();
    if (!supply_refused_ && !locked_) {
      (index == sector_index ? sector_failed_ : mirror_failed_) = true;
    }
  }

  // With the mirror failed, States only go beside the calibration in use.
  bool SectorCurrent() {
    PersistentData data;
    return ReadChunk(chunk_address(0), &data) == CHUNK_VALID && \
        data.SameCalibration(*persistent_data_);
  }

  // True once the sector holds one as good, read back; if it doesn't,
  // writes the mirror's there first.
  bool SectorUsable(const PersistentData& mirror) {
    PersistentData data;
    if (ReadChunk(chunk_address(0), &data) == CHUNK_VALID &&
        (!Usable(mirror) || (Usable(data) &&
            (!reference_ || !data.SameCalibration(*reference_) ||
                mirror.SameCalibration(*reference_))))) {
      return true;
    }
    if (!WriteCalibration(sector_index, FLASH_STORAGE_BASE, mirror)) {
      return false;
    }
    next_state_chunk_index_ = 1;
    return true;
  }

  bool Sane(const PersistentData& data) const {
    return !sane_ || sane_(data, *reference_);
  }

  bool EraseSector(uint32_t index, uint32_t address) {
    if (locked_) {
      return false;
    }
    if (index == sector_index && sector_failed_) {
      return false;
    }
    for (int attempt = 0; attempt < kFlashAttempts; ++attempt) {
      if (Flash::SupplyLow()) {
        supply_refused_ = true;
        return false;
      }
      ClearErrors();
      FLASH_EraseInitTypeDef erase_params;
      erase_params.TypeErase = FLASH_TYPEERASE_SECTORS;
      erase_params.Banks = (index < 8) ? FLASH_BANK_1 : FLASH_BANK_2;
      erase_params.Sector = index % 8;  // Within its bank.
      erase_params.NbSectors = 1;
      erase_params.VoltageRange = FLASH_VOLTAGE_RANGE_4;

      if (index == sector_index) {
        next_state_chunk_index_ = REWRITE_NEEDED;
      }
      uint32_t sector_error;
      if (HAL_FLASHEx_Erase(&erase_params, &sector_error) == HAL_OK) {
        // The D-cache may still hold the records read before the erase.
        SCB_InvalidateDCache_by_Addr(
            (uint32_t*)(address),
            FLASH_STORAGE_LAST - FLASH_STORAGE_BASE);
        if (Flash::IsBlank(address, FLASH_STORAGE_LAST - FLASH_STORAGE_BASE)) {
          return true;
        }
      }
    }
    return false;
  }

  // Reads the newest State copy in the mirror, back from its last used slot
  // over torn ones to a cleared word. Sets the first free slot, past the
  // end when full.
  bool ReadMirrorState(StateData* state_data, uint16_t* free_slot) {
    uint16_t index = 1;
    while (mirror_address(index + 1) <= MIRROR_LAST && \
        !Flash::IsBlank(mirror_address(index), ChunkSize<StateData>())) {
      ++index;
    }
    *free_slot = index;
    while (--index) {
      StateData copy;
      const ChunkStatus status = ReadChunk(mirror_address(index), &copy);
      if (status == CHUNK_VALID) {
        *state_data = copy;
        return true;
      } else if (status == CHUNK_INVALID && Retired(index)) {
        return false;
      }
    }
    return false;
  }

  // A State copy is made only where two cleared words can follow it to
  // retire it.
  bool CopyFits(uint16_t slot) {
    return mirror_address(slot + 3) <= MIRROR_LAST;
  }

  bool Retired(uint16_t index) {
    uint32_t words[BLOCK_SIZE / 4];
    if (!Flash::Read(mirror_address(index), words, BLOCK_SIZE)) {
      return false;
    }
    for (size_t i = 0; i < BLOCK_SIZE / 4; ++i) {
      if (words[i]) {
        return false;
      }
    }
    return true;
  }

  // Reads a whole chunk in one masked read.
  template<typename T>
  ChunkStatus ReadChunk(uint32_t address, T* data) {
    struct {
      ChunkHeader h;
      T data;
    } chunk;
    if (!Flash::Read(address, &chunk, sizeof(chunk))) {
      return CHUNK_UNREADABLE;
    }
    if (chunk.h.tag == T::tag &&
        chunk.h.size == sizeof(T) &&
        Checksum(&chunk.data, sizeof(T)) == chunk.h.checksum) {
      memcpy(data, &chunk.data, sizeof(T));
      return CHUNK_VALID;
    } else {
      return CHUNK_INVALID;
    }
  }

  // Programs the chunk only onto blank flash, and checks it reads back.
  template<typename T>
  bool WriteChunk(uint32_t flash_address, const T* data) {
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

  bool ProgramWord(uint32_t address, const uint8_t* buffer) {
    if (locked_) {
      return false;
    }
    for (int attempt = 0; attempt < kFlashAttempts; ++attempt) {
      if (!Flash::IsBlank(address, BLOCK_SIZE)) {
        return false;
      }
      if (Flash::SupplyLow()) {
        supply_refused_ = true;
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
      return FLASH_STORAGE_BASE + ChunkSize<PersistentData>() + ChunkSize<StateData>() * (index - 1);
    }
  }

  // The mirror's State slots are laid out as the sector's.
  uint32_t mirror_address(size_t index) {
    return MIRROR_BASE + chunk_address(index) - FLASH_STORAGE_BASE;
  }

  uint16_t Checksum(const void* data, size_t size) const {
    uint16_t sum = 0;
    const char* bytes = static_cast<const char*>(data);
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
  uint16_t next_state_chunk_index_;
  // Damaged storage found at power-up: nothing is erased or programmed
  // until a repair succeeds.
  bool locked_;
  bool supply_refused_;
  // An erase or rewrite failed with the supply good.
  bool sector_failed_;
  bool mirror_failed_;
  CalibrationCheck check_;
  CalibrationCheck sane_;
  const PersistentData* reference_;

  DISALLOW_COPY_AND_ASSIGN(ChunkStorage);
};

}  // namespace beads

#endif  // BEADS_SETTINGS_STORAGE_H_
