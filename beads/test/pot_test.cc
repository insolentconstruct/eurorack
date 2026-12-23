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
// The knob controller: hold-and-turn editing and catch-up.

#include <cmath>

#include "beads/pot_controller.h"
#include "beads/test/test_checker.h"
#include "beads/test/test_fpu.h"

using namespace beads;
using namespace std;

static void Turn(PotController* pot, float value) {
  pot->ProcessControlRate(value);
  pot->ProcessUIRate();
}

static bool Near(float a, float b) {
  return fabsf(a - b) < 0.001f;
}

// Main parameter at 0.5, then hold, turn to 0.75 and release.
static void HoldAndTurn(PotController* pot) {
  pot->Init(1.0f, 0.0f);
  Turn(pot, 0.5f);
  pot->Lock();
  Turn(pot, 0.75f);
  pot->Unlock();
}

void TestCatchUp() {
  test_checker.Start("TestCatchUp");
  PotController pot;
  HoldAndTurn(&pot);
  Turn(&pot, 0.75f);
  CHECK(pot.main_parameter() == 0.5f);
  CHECK(pot.hidden_parameter() == 0.75f);
  // Relative, and faster towards the end stop the value is further from.
  Turn(&pot, 0.76f);
  CHECK(Near(pot.main_parameter(), 0.5199f));
  for (int i = 77; i <= 100; ++i) {
    Turn(&pot, i * 0.01f);
  }
  CHECK(Near(pot.main_parameter(), 1.0f));
  Turn(&pot, 0.3f);
  Turn(&pot, 0.2f);
  CHECK(Near(pot.main_parameter(), 0.2f));
}

// A second hold before the knob has caught up keeps the value being played.
void TestLockDuringCatchUp() {
  test_checker.Start("TestLockDuringCatchUp");
  for (int moves = 0; moves < 2; ++moves) {
    PotController pot;
    HoldAndTurn(&pot);
    if (moves) {
      Turn(&pot, 0.76f);
    }
    const float played = pot.main_parameter();
    pot.Lock();
    Turn(&pot, 0.6f);
    CHECK(pot.editing_hidden_parameter());
    CHECK(pot.hidden_parameter() == 0.6f);
    CHECK(pot.main_parameter() == played);
    pot.Unlock();
    Turn(&pot, 0.59f);
    CHECK(fabsf(pot.main_parameter() - played) < 0.02f);
  }
}

// Once caught up, a hold stores the knob position again.
void TestLockAfterCatchUp() {
  test_checker.Start("TestLockAfterCatchUp");
  PotController pot;
  HoldAndTurn(&pot);
  for (int i = 76; i <= 100; ++i) {
    Turn(&pot, i * 0.01f);
  }
  Turn(&pot, 0.4f);
  pot.Lock();
  Turn(&pot, 0.8f);
  pot.Unlock();
  Turn(&pot, 0.81f);
  CHECK(fabsf(pot.main_parameter() - 0.4f) < 0.04f);
}

// Unlocking a knob that is not held changes nothing.
void TestUnlockUnheld() {
  test_checker.Start("TestUnlockUnheld");
  PotController pot;
  HoldAndTurn(&pot);
  pot.Unlock();
  Turn(&pot, 0.76f);
  CHECK(Near(pot.main_parameter(), 0.5199f));
  // Held during catch-up, which the knob then completes: the flag stays set.
  PotController stale;
  HoldAndTurn(&stale);
  stale.Lock();
  stale.Unlock();
  for (int i = 76; i <= 100; ++i) {
    Turn(&stale, i * 0.01f);
  }
  Turn(&stale, 0.3f);
  Turn(&stale, 0.2f);
  stale.Unlock();
  Turn(&stale, 0.21f);
  CHECK(Near(stale.main_parameter(), 0.21f));
}

int main() {
  InitTestFpu();
  TestCatchUp();
  TestLockDuringCatchUp();
  TestLockAfterCatchUp();
  TestUnlockUnheld();
  return test_checker.failures() ? 1 : 0;
}
