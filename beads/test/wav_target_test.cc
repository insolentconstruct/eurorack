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
// Host checks for the blob-enabled and embedded WAV targets.

#include <cstdio>
#include <string>

#include "beads/test/test_checker.h"

void TestWavTarget() {
  test_checker.Start("TestWavTarget");
  char line[256];
  FILE* blob = popen(
      "make -s -f beads/makefile DEP_FILE=/dev/null -o /dev/null "
      "TARGET_BIN=wav-test-app.bin -o wav-test-app.bin wav 2>&1", "r");
  if (!CHECK(blob != NULL)) {
    return;
  }
  std::string output;
  while (fgets(line, sizeof(line), blob)) {
    output += line;
  }
  CHECK(pclose(blob) != 0);
  CHECK(output.find("beads/build/build.sh OUTPUT_DIR --wav") !=
      std::string::npos);

  FILE* embedded = popen(
      "make -ns -f beads/makefile DEP_FILE=/dev/null -o /dev/null PLAITS_BLOBS=0 "
      "TARGET_BIN=wav-test-app.bin -o wav-test-app.bin wav 2>&1", "r");
  if (!CHECK(embedded != NULL)) {
    return;
  }
  output.clear();
  while (fgets(line, sizeof(line), embedded)) {
    output += line;
  }
  CHECK(pclose(embedded) == 0);
  CHECK(output.find("stm_audio_bootloader/qpsk/encoder.py") !=
      std::string::npos);
}

int main() {
  TestWavTarget();
  return test_checker.failures() ? 1 : 0;
}
