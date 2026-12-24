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

#ifndef BEADS_BACKGROUND_BUFFER_BACKUP_H_
#define BEADS_BACKGROUND_BUFFER_BACKUP_H_

#include "stmlib/stmlib.h"
#include "stmlib/system/system_clock.h"

namespace beads {
  
class Processor;
class Settings;

class BackgroundBufferBackup {
 public:
  BackgroundBufferBackup() { }
  ~BackgroundBufferBackup() { }
  
  void Init(Processor* processor, Settings* settings);
  // For an engine change: a refused thaw save stays pending (#483).
  void Restart();
  bool Load();
  void Process(bool freeze_state);
  inline void set_suspended(bool suspended) { suspended_ = suspended; }
  // Process() may not have run for a while: a FREEZE waits from now.
  inline void RestartFreezeTimer() {
    freeze_start_time_ = stmlib::system_clock.milliseconds();
  }
  
  void EraseSector();
  void WriteBlock();
  bool SaveState(bool freeze_state);
  void SaveThaw();
  // Where Process doesn't run: synth mode and Spectral, without FREEZE.
  void RetryThaw();
  // After a settings repair: erases the sectors holding an unreadable word.
  void EraseDamagedSectors();
  
  inline bool busy() const { return remaining_bytes_ || remaining_sectors_; }
  inline bool saving() const { return busy() || retry_pending_; }
  
  // One flash word; the stock firmware reads tag to mono only. padding and
  // reserved are zero; trimmed_frames and overhang are ignored by stock
  // firmware.
  struct BufferBackupHeader {
    uint32_t tag;
    int32_t write_ptr;
    uint8_t media;
    uint8_t mono;
    uint8_t padding[2];
    uint32_t crc;  // Audio, then this header with crc = 0.
    uint32_t crc_tag;
    uint32_t trimmed_frames;
    uint8_t reserved[6];
    uint8_t overhang[2];  // The last 12-bit item's bytes past the audio.
  };

 private:
  void CommitSave();
  void ScheduleRetry();
  bool Valid(const BufferBackupHeader& header) const;
  bool EraseBufferSector(uint32_t sector, int attempts, bool recovery);

  Processor* processor_;
  Settings* settings_;
  
  size_t write_offset_;
  size_t remaining_bytes_;
  size_t remaining_sectors_;
  uint32_t crc_;
  // The trim of the backup in flash, kept from its header.
  uint32_t saved_trimmed_frames_;
  uint32_t freeze_start_time_;
  
  uint32_t backup_delay_;
  uint32_t thaw_start_time_;
  uint32_t retry_start_time_;
  int retry_count_;
  bool freeze_state_;
  bool save_started_;
  bool previous_freeze_state_;
  volatile bool retry_pending_;
  // A thaw save refused for a low supply, retried once it recovers, up to
  // kMaxBackupRetries times, as backups are.
  bool thaw_pending_;
  int thaw_retries_;
  uint32_t thaw_time_;
  bool commit_pending_;
  bool suspended_;
  
  DISALLOW_COPY_AND_ASSIGN(BackgroundBufferBackup);
};

}  // namespace beads

#endif  // BEADS_BACKGROUND_BUFFER_BACKUP_H_