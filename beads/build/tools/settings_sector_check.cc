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
// Load a settings sector image with stmlib's ChunkStorage, as stock firmware
// does at boot, and print whether it loaded, the calibration record and the
// settings record in hex. Given a calibration copy sector image too, load
// both as this firmware does and print its calibration, State and options.
// Given three output paths as well, start with writes enabled and save the
// settings sector, the copy sector and the staging area as that start left them.

#include <sys/mman.h>

#include <cstdio>

#define private public
#include "beads/settings.h"
#undef private

bool test_down[4];
uint32_t test_writes;

using namespace beads;

namespace {

void Print(const char* name, const void* data, size_t size) {
  const uint8_t* bytes = static_cast<const uint8_t*>(data);
  printf("%s ", name);
  for (size_t i = 0; i < size; ++i) {
    printf("%02x", bytes[i]);
  }
  printf("\n");
}

bool Load(const char* path, uint32_t address) {
  FILE* f = fopen(path, "rb");
  const bool loaded = f && \
      fread(reinterpret_cast<void*>(address), 1, 0x20000, f) == 0x20000;
  if (f) {
    fclose(f);
  }
  return loaded;
}

bool Save(const char* path, uint32_t address, size_t size) {
  FILE* f = fopen(path, "wb");
  const bool saved = f && \
      fwrite(reinterpret_cast<void*>(address), 1, size, f) == size;
  return f && !fclose(f) && saved;
}

}  // namespace

int main(int argc, char** argv) {
  // The staging tail of sector 13 (blank), the copy and settings sectors.
  void* const bank = reinterpret_cast<void*>(0x081c0000 - kStagingSize);
  const size_t size = 0x40000 + kStagingSize;
  if ((argc != 2 && argc != 3 && argc != 6) || mmap(bank, size, PROT_READ | PROT_WRITE,
      MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != bank) {
    return 2;
  }
  memset(bank, 255, size);
  if (!Load(argv[1], 0x081e0000) ||
      (argc > 2 && !Load(argv[2], 0x081c0000))) {
    return 2;
  }
  if (argc > 2) {
    if (argc == 3) {
      TestFlashBudget() = 0;  // Read only: nothing written.
    }
    Settings settings;
    settings.Init(false);
    printf("locked %d\n", settings.write_locked());
    printf("record %d\n", settings.chunk_storage_.record_found());
    Print("calibration", &settings.persistent_data(), sizeof(PersistentData));
    Print("settings", &settings.state(), sizeof(State));
    Print("options", &settings.record_, sizeof(OptionsRecord));
    if (argc == 6 && (!Save(argv[3], 0x081e0000, 0x20000) ||
        !Save(argv[4], 0x081c0000, 0x20000) ||
        !Save(argv[5], 0x081c0000 - kStagingSize, kStagingSize))) {
      return 2;
    }
    return 0;
  }
  PersistentData persistent_data = { };
  State state = { };
  stmlib::ChunkStorage<15, PersistentData, State> storage;
  const bool loaded = storage.Init(&persistent_data, &state);
  printf("loaded %d\n", loaded);
  Print("calibration", &persistent_data, sizeof(persistent_data));
  Print("settings", &state, sizeof(state));
  return 0;
}
