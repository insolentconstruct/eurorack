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
// The friendly state machine that saves the buffer in the background.

#include "beads/background_buffer_backup.h"

#include "stmlib/system/system_clock.h"
#include "stmlib/utils/crc32.h"

#include "beads/drivers/flash.h"
#include "beads/dsp/processor.h"
#include "beads/settings.h"

namespace beads {

const uint32_t kFreezeTag = 0x5a5a5246;  // FRZZ

using namespace std;
using namespace stmlib;

const size_t kFlashWordSize = 32;
const uint32_t kBackupDelay = 10000; // milliseconds
const uint32_t kMaxBackupDelay = 320000;
const uint32_t kBackupResetDelay = 60000;
const int kMaxBackupRetries = 3;
const size_t kNumSectors = 6;
const uint32_t kSectorSize = Sector<9>::start - Sector<8>::start;
const uint32_t kCrcTag = 0x31435243;  // CRC1

// Stereo frames in the buffer, by media. Mono has twice as many.
const int kMaxDelay[] = {
  kDelayBufferSizeBits / 16,
  kDelayBufferSizeBits / 24,
  kDelayBufferSizeBits / 24,
  kDelayBufferSizeBits / 32
};

void BackgroundBufferBackup::Init(Processor* processor, Settings* settings) {
  STATIC_ASSERT(sizeof(BufferBackupHeader) == kFlashWordSize, one_flash_word);
  STATIC_ASSERT(kFlashWordSize + kDelayBufferSizeBits / 8 <= \
      kNumSectors * kSectorSize - kStagingSize, staging_past_the_buffer);
  processor_ = processor;
  settings_ = settings;
  suspended_ = false;
  
  backup_delay_ = kBackupDelay;
  thaw_start_time_ = system_clock.milliseconds();
  freeze_state_ = false;
  save_started_ = false;
  previous_freeze_state_ = false;
  retry_count_ = 0;
  retry_pending_ = false;
  released_ = false;
  thaw_pending_ = false;
  thaw_retries_ = 0;
  thaw_time_ = 0;
  commit_pending_ = false;
  remaining_sectors_ = 0;
  remaining_bytes_ = 0;
  write_offset_ = 0;
  saved_trimmed_frames_ = 0;
}

void BackgroundBufferBackup::Restart() {
  const bool thaw_pending = thaw_pending_;
  const int thaw_retries = thaw_retries_;
  const uint32_t thaw_time = thaw_time_;
  Init(processor_, settings_);
  thaw_pending_ = thaw_pending;
  thaw_retries_ = thaw_retries;
  thaw_time_ = thaw_time;
}

bool BackgroundBufferBackup::Load() {
  bool frozen = settings_->state().frozen && \
      !settings_->state().disable_autosave;
  if (frozen) {
    BufferBackupHeader header;
    if (Flash::Read(Sector<8>::start, &header, sizeof(header)) && \
        Valid(header)) {
      processor_->Configure(
          Processor::Media(header.media),
          bool(header.mono));

      bool readable = true;
      for (size_t i = 0;
           readable && i < kDelayBufferSizeBits / 8;
           i += kFlashWordSize) {
        uint32_t address = Sector<8>::start + uint32_t(i) + kFlashWordSize;
        uint32_t words[kFlashWordSize / 4];
        readable = Flash::Read(address, words, kFlashWordSize);
        const uint8_t* flash_ptr = (const uint8_t*)(words);
        copy(
            &flash_ptr[0],
            &flash_ptr[kFlashWordSize],
            processor_->delay_buffer_raw_bytes(i));
      }

      if (readable) {
        copy(
            &header.overhang[0],
            &header.overhang[sizeof(header.overhang)],
            processor_->delay_buffer_raw_bytes(kDelayBufferSizeBits / 8));
        processor_->RebuildDelayTail();
        *processor_->mutable_delay_write_ptr() = header.write_ptr;
        saved_trimmed_frames_ = header.trimmed_frames;
        *processor_->mutable_delay_duration() =
            (kMaxDelay[header.media] << header.mono) - header.trimmed_frames;
      } else {
        // An unreadable word: start unfrozen, without the partial copy.
        for (size_t i = 0; i < kDelayBufferSizeBits / 8; i += kFlashWordSize) {
          uint8_t* bytes = processor_->delay_buffer_raw_bytes(i);
          fill(&bytes[0], &bytes[kFlashWordSize], 0);
        }
        frozen = false;
      }
    } else {
      frozen = false;
    }
  }
  freeze_start_time_ = system_clock.milliseconds();
  previous_freeze_state_ = frozen;
  freeze_state_ = frozen;
  return frozen;
}

bool BackgroundBufferBackup::Valid(const BufferBackupHeader& header) const {
  if (header.tag != kFreezeTag ||
      header.media > Processor::MEDIA_DIGITAL ||
      header.mono > 1 ||
      header.write_ptr < 0 ||
      header.write_ptr >= kMaxDelay[header.media] << header.mono) {
    return false;
  }
  // Stock writes no CRC, nor its header last: one cut short would load (#484).
  if (header.crc_tag != kCrcTag) {
    return false;
  }
  if (header.trimmed_frames >
      uint32_t(kMaxDelay[header.media] << header.mono)) {
    return false;
  }
  BufferBackupHeader h = header;
  h.crc = 0;
  uint32_t crc = 0;
  uint32_t block[kFlashCheckBlockSize / 4];
  for (size_t i = 0; i < kDelayBufferSizeBits / 8; i += sizeof(block)) {
    const size_t size = min(kDelayBufferSizeBits / 8 - i, sizeof(block));
    if (!Flash::Read(
            Sector<8>::start + kFlashWordSize + uint32_t(i), block, size)) {
      return false;
    }
    crc = crc32(crc, block, size);
  }
  return crc32(crc, &h, sizeof(h)) == header.crc;
}

bool BackgroundBufferBackup::SaveState(bool frozen) {
  settings_->mutable_state()->frozen = frozen;
  // A release seen during a failed write stops its sector rewrite.
  return settings_->SaveState(frozen ? &released_ : NULL);
}

void BackgroundBufferBackup::RetryThaw() {
  // After 10, 20 and 40 s, as backups: a supply that keeps dipping mid-save
  // can't erase on every pass, nor a brief one use up the retries.
  if (thaw_pending_ && !Flash::SupplyLow() &&
      thaw_retries_ < kMaxBackupRetries &&
      system_clock.milliseconds() - thaw_time_ >=
          (kBackupDelay << thaw_retries_)) {
    ++thaw_retries_;
    SaveThaw();
  }
}

// One refused for a low supply is retried once it recovers (#483).
void BackgroundBufferBackup::SaveThaw() {
  thaw_pending_ = !SaveState(false) && settings_->supply_refused();
  thaw_time_ = system_clock.milliseconds();
}

void BackgroundBufferBackup::CommitSave() {
  retry_pending_ = true;  // Keep the save indicator active during the write.
  // The slower writes first, so the look at released_ comes just before the
  // flag.
  const bool prepared = settings_->PrepareState();
  if (!released_) {
    if (prepared && SaveState(true)) {
      retry_pending_ = false;
      thaw_pending_ = false;
      commit_pending_ = false;
    } else {
      settings_->mutable_state()->frozen = false;
      ScheduleRetry();
      // Cancelled for a release: boot still loads unfrozen. No thaw save,
      // which would rewrite the settings sector for the failed word.
      if (settings_->save_cancelled()) {
        previous_freeze_state_ = false;
      }
    }
  }
  // The main loop misses a gate that drops and rises while it is busy.
  if (released_) {
    Process(false);
  }
}

void BackgroundBufferBackup::ScheduleRetry() {
  retry_pending_ = retry_count_ < kMaxBackupRetries &&
      !settings_->write_locked();
  if (retry_pending_) {
    retry_start_time_ = system_clock.milliseconds();
  }
  remaining_sectors_ = remaining_bytes_ = 0;
}

void BackgroundBufferBackup::EraseSector() {
  if (remaining_sectors_) {
    // Settings staged in sector 13 go back to sectors 14 and 15 first.
    if (settings_->staging_needed()) {
      settings_->SaveState();
      if (settings_->staging_needed()) {
        ScheduleRetry();
        return;
      }
    }
    save_started_ = true;
    // The header's sector first: an interrupted backup is never loaded.
    const uint32_t sector = kNumSectors - remaining_sectors_;
    if (!EraseBufferSector(sector, kFlashAttempts, false)) {
      ScheduleRetry();
      return;
    }
    --remaining_sectors_;
  
    if (!remaining_sectors_) {
      write_offset_ = 0;
      crc_ = 0;
      remaining_bytes_ = kDelayBufferSizeBits / 8;
      // Cleared only here, before any audio is read: a release seen from now
      // on can leave the backup stale.
      released_ = false;
    }
  }
}

class FlashLock {
 public:
  FlashLock() { }
  ~FlashLock() { HAL_FLASH_Lock(); }

 private:
  DISALLOW_COPY_AND_ASSIGN(FlashLock);
};

void BackgroundBufferBackup::WriteBlock() {
  if (remaining_bytes_) {
    const FlashLock lock;
    HAL_FLASH_Unlock();  // A settings save may have locked it.
    uint8_t* source = processor_->delay_buffer_raw_bytes(write_offset_);
    uint8_t buffer[kFlashWordSize];
    copy(&source[0], &source[kFlashWordSize], &buffer[0]);
        
    uint32_t flash_address = \
        Sector<8>::start + uint32_t(write_offset_) + kFlashWordSize;
    if (Flash::SupplyLow()) {
      ScheduleRetry();
      return;
    }
    Flash::ClearErrors();
    if (settings_->write_locked() || HAL_FLASH_Program(
        FLASH_TYPEPROGRAM_FLASHWORD,
        flash_address,
        (uint64_t)(&buffer[0])) != HAL_OK) {
      ScheduleRetry();
      return;
    }
    crc_ = crc32(crc_, &buffer[0], kFlashWordSize);
    write_offset_ += kFlashWordSize;
    
    // The last word stays counted until the backup is checked and committed,
    // so busy() holds until then.
    if (remaining_bytes_ > kFlashWordSize) {
      remaining_bytes_ -= kFlashWordSize;
    } else {
      // The header goes last, once all the audio is in.
      BufferBackupHeader header;
      header.tag = kFreezeTag;
      header.write_ptr = *processor_->mutable_delay_write_ptr();
      header.media = processor_->media();
      header.mono = processor_->mono();
      fill(&header.padding[0], &header.padding[sizeof(header.padding)], 0);
      header.crc = 0;
      header.crc_tag = kCrcTag;
      header.trimmed_frames = (kMaxDelay[header.media] << header.mono) -
          *processor_->mutable_delay_duration();
      fill(&header.reserved[0], &header.reserved[sizeof(header.reserved)], 0);
      const uint8_t* overhang = processor_->delay_buffer_raw_bytes(
          kDelayBufferSizeBits / 8);
      copy(&overhang[0], &overhang[sizeof(header.overhang)],
          &header.overhang[0]);
      header.crc = crc32(crc_, &header, sizeof(header));
      if (Flash::SupplyLow()) {
        ScheduleRetry();
        return;
      }
      Flash::ClearErrors();
      if (settings_->write_locked() || HAL_FLASH_Program(
          FLASH_TYPEPROGRAM_FLASHWORD,
          Sector<8>::start,
          (uint64_t)(&header)) != HAL_OK) {
        ScheduleRetry();
        return;
      }
      // A word can program without an error and still read back wrong. No
      // retry, which would erase again: the next freeze saves.
      if (Flash::Read(Sector<8>::start, &header, sizeof(header)) &&
          Valid(header)) {
        saved_trimmed_frames_ = header.trimmed_frames;
        // The buffer is complete; only the frozen flag still needs saving.
        commit_pending_ = true;
        retry_count_ = 0;
        CommitSave();
      } else if (released_) {
        Process(false);
      }
      remaining_bytes_ = 0;
    }
  }
}

void BackgroundBufferBackup::Process(bool freeze_state) {
  if (suspended_) {
    if (!freeze_state) {
      RetryThaw();  // Oliverb and Abyss.
    }
    return;
  }
  const uint32_t now = system_clock.milliseconds();
  // Not while frozen, where a backup may be under way: its first erase
  // removes the old recording. A thaw in this pass saves it below, once.
  if (!freeze_state && !previous_freeze_state_) {
    RetryThaw();
  }
  if (!freeze_state) {
    if (freeze_state_) {
      thaw_start_time_ = now;
    }
    // Each backup, finished or cut short, doubles the next wait (#476).
    if (save_started_) {
      backup_delay_ = min(backup_delay_ * 2, kMaxBackupDelay);
      save_started_ = false;
    }
    if (now - thaw_start_time_ >= kBackupResetDelay) {
      backup_delay_ = kBackupDelay;
    }
    if (previous_freeze_state_) {
      // Abort current save op.
      remaining_sectors_ = remaining_bytes_ = 0;
      thaw_retries_ = 0;
      SaveThaw();
    }
    retry_count_ = 0;
    retry_pending_ = false;
    commit_pending_ = false;
    freeze_start_time_ = system_clock.milliseconds();
    previous_freeze_state_ = false;
  } else {
    // A trim can change the length while a gate keeps FREEZE on.
    if (previous_freeze_state_ && !busy() && settings_->state().frozen) {
      const uint32_t trimmed_frames =
          (kMaxDelay[processor_->media()] << processor_->mono()) -
          *processor_->mutable_delay_duration();
      if (trimmed_frames != saved_trimmed_frames_) {
        previous_freeze_state_ = false;
        freeze_start_time_ = now;
        thaw_retries_ = 0;
        SaveThaw();
      }
    }
    if ((now - freeze_start_time_) >= backup_delay_ &&
        !previous_freeze_state_ && !settings_->state().disable_autosave) {
      previous_freeze_state_ = true;
      remaining_sectors_ = kNumSectors;
      if (settings_->state().frozen) {
        thaw_retries_ = 0;
        SaveThaw();  // Stale: its backup was not loaded at boot.
      }
    } else if (retry_pending_ && !settings_->state().disable_autosave &&
        now - retry_start_time_ >= (kBackupDelay << retry_count_)) {
      ++retry_count_;
      if (commit_pending_) {
        CommitSave();
      } else {
        // Erase again before programming any partially written flash word.
        remaining_sectors_ = kNumSectors;
        retry_pending_ = false;
      }
    }
  }
  freeze_state_ = freeze_state;
  EraseSector();
  WriteBlock();
}


void BackgroundBufferBackup::EraseDamagedSectors() {
  for (uint32_t i = 0; i < kNumSectors; ++i) {
    if (!Flash::IsReadable(Sector<8>::start + i * kSectorSize, kSectorSize)) {
      EraseBufferSector(i, kFlashAttempts, true);
    }
  }
  HAL_FLASH_Lock();
}

// Bank 2 sectors 0 to 5, checked as settings_storage.h checks its erases.
bool BackgroundBufferBackup::EraseBufferSector(
    uint32_t sector, int attempts, bool recovery) {
  if (recovery ? settings_->storage_damaged() : settings_->write_locked()) {
    return false;
  }
  const FlashLock lock;
  HAL_FLASH_Unlock();
  for (int attempt = 0; attempt < attempts; ++attempt) {
    FLASH_EraseInitTypeDef erase_params;
    erase_params.TypeErase = FLASH_TYPEERASE_SECTORS;
    erase_params.Banks = FLASH_BANK_2;
    erase_params.Sector = sector;
    erase_params.NbSectors = 1;
    erase_params.VoltageRange = FLASH_VOLTAGE_RANGE_4;
    uint32_t sector_error;
    if (Flash::SupplyLow()) {
      return false;
    }
    Flash::ClearErrors();
    if (HAL_FLASHEx_Erase(&erase_params, &sector_error) == HAL_OK && \
        Flash::IsBlank(Sector<8>::start + sector * kSectorSize, kSectorSize)) {
      return true;
    }
  }
  return false;
}

}  // namespace beads
