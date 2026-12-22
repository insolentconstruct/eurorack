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
// Grain trigger modes and timing.

#include <cmath>
#include <cstdio>

#include <climits>

#include "stmlib/utils/random.h"

#define private public
#include "beads/dsp/trigger_generator.h"
#undef private
#include "beads/test/test_checker.h"

using namespace beads;
using namespace stmlib;

const int kSampleRate = 48000;

int Count(SeedButtonState state, float density, float linear_fm,
    float exponential_fm, int samples, int* shortest, int* longest,
    bool external) {
  TriggerGenerator generator;
  generator.Init(kSampleRate);
  Random::Seed(1234567);
  int count = 0;
  int previous = -1;
  *shortest = samples;
  *longest = 0;
  for (int i = 0; i < samples; ++i) {
    TriggerGenerator::Output o;
    GateFlags flags = GATE_FLAG_HIGH;
    generator.Render(external ? SEED_BUTTON_STATE_OFF : state,
        external ? &flags : NULL, density, linear_fm, exponential_fm, &o, 1);
    CHECK(o.fractional_sample >= 0.0f && o.fractional_sample <= 1.0f);
    if (o.trigger) {
      if (previous >= 0) {
        const int interval = i - previous;
        if (interval < *shortest) {
          *shortest = interval;
        }
        if (interval > *longest) {
          *longest = interval;
        }
      }
      previous = i;
      ++count;
    }
  }
  return count;
}

void TestDensityModulation() {
  test_checker.Start("TestDensityModulation");
  int shortest, longest;
  const int slow = Count(SEED_BUTTON_STATE_LOCKED, 0.2f, 0, 0,
      kSampleRate * 4, &shortest, &longest, false);
  const int fast = Count(SEED_BUTTON_STATE_LOCKED, 0.2f, -0.1f, 0,
      kSampleRate * 4, &shortest, &longest, false);
  CHECK(slow > 0 && fast > slow * 2);
  const int held = Count(SEED_BUTTON_STATE_ON, 0.1f, 0, 0,
      kSampleRate * 4, &shortest, &longest, false);
  CHECK(held == fast);
  CHECK(Count(SEED_BUTTON_STATE_OFF, 0.2f, 0, 0,
      kSampleRate * 4, &shortest, &longest, true) == slow);
  CHECK(Count(SEED_BUTTON_STATE_OFF, 0.1f, 0, 0,
      kSampleRate * 4, &shortest, &longest, true) == fast);
}

void TestLatchedNoonSilence() {
  test_checker.Start("TestLatchedNoonSilence");
  const float densities[] = { 0.48f, 0.5f, 0.52f };
  for (int j = 0; j < 3; ++j) {
    TriggerGenerator generator;
    generator.Init(kSampleRate);
    TriggerGenerator::Output out[48];
    generator.Render(SEED_BUTTON_STATE_LOCKED, NULL, 0, 0, 0, out, 48);
    for (int block = 0; block < 1000; ++block) {
      generator.Render(SEED_BUTTON_STATE_LOCKED, NULL, densities[j],
          0, 0, out, 48);
      for (int i = 0; i < 48; ++i) {
        CHECK(!out[i].trigger && !out[i].gate);
        CHECK(out[i].fractional_sample == 0.0f);
      }
    }
  }
}

void TestRegularDensityRate() {
  test_checker.Start("TestRegularDensityRate");
  int shortest, longest;
  const int count = Count(SEED_BUTTON_STATE_LOCKED, 0, 0, 0,
      kSampleRate * 10, &shortest, &longest, false);
  CHECK(std::abs(count - 1308) <= 2);
  CHECK(shortest == 366 && longest == 367);
  const int slower = Count(SEED_BUTTON_STATE_LOCKED, 0.1f, 0, 0,
      kSampleRate * 10, &shortest, &longest, false);
  CHECK(slower < count / 2);
  CHECK(longest - shortest <= 1);
}

void TestRandomDensityRate() {
  test_checker.Start("TestRandomDensityRate");
  int shortest, longest;
  const int slow = Count(SEED_BUTTON_STATE_LOCKED, 0.8f, 0, 0,
      kSampleRate * 20, &shortest, &longest, false);
  CHECK(longest > shortest * 2);
  const int fast = Count(SEED_BUTTON_STATE_LOCKED, 1, 0, 0,
      kSampleRate * 20, &shortest, &longest, false);
  CHECK(longest > shortest * 2);
  CHECK(fast > slow * 4);
  // Mean interval is 0.883 / 65.41 Hz: about 1481 grains in 20 s, with a
  // standard deviation near 20.
  CHECK(fast > 1360 && fast < 1600);
}

// Mean pulses per second of the unlatched, free-running clock.
float Rate(float density) {
  int shortest, longest;
  const int samples = kSampleRate * 200;
  return Count(SEED_BUTTON_STATE_LOCKED, density, 0, 0,
      samples, &shortest, &longest, false) * float(kSampleRate) / samples;
}

void TestFineDensityEnds() {
  test_checker.Start("TestFineDensityEnds");
  // Stock and fine rates agree at both ends and at the noon edges.
  const float same[] = { 0.0f, 1.0f, 0.4799f, 0.5201f };
  for (int i = 0; i < 4; ++i) {
    TriggerGenerator::set_fine_density_ends(false);
    const float stock = Rate(same[i]);
    TriggerGenerator::set_fine_density_ends(true);
    CHECK(std::abs(Rate(same[i]) / stock - 1.0f) < 0.02f);
  }
  // A quarter turn from either end: 3.84 octaves below stock, 1.92 fine.
  const float quarter[] = { 0.24f, 0.76f };
  const float end[] = { 0.0f, 1.0f };
  for (int i = 0; i < 2; ++i) {
    TriggerGenerator::set_fine_density_ends(false);
    const float stock = log2f(Rate(end[i]) / Rate(quarter[i]));
    TriggerGenerator::set_fine_density_ends(true);
    const float fine = log2f(Rate(end[i]) / Rate(quarter[i]));
    CHECK(std::abs(stock - 3.84f) < 0.1f);
    CHECK(std::abs(fine - 1.92f) < 0.1f);
  }
  // Toward noon the rate only falls, on the regular side.
  float previous = 1e6f;
  for (int i = 0; i < 48; ++i) {
    const float rate = Rate(i * 0.01f);
    CHECK(rate < previous);
    previous = rate;
  }
  // The end rate is stock's: 130.8 Hz.
  int shortest, longest;
  Count(SEED_BUTTON_STATE_LOCKED, 0, 0, 0,
      kSampleRate, &shortest, &longest, false);
  CHECK(shortest == 366 && longest == 367);
  TriggerGenerator::set_fine_density_ends(false);
}

// Ten seconds of triggers with SEED latched and SEED patched.
void Latched(SeedButtonState state, float density, int period,
    bool* trigger) {
  TriggerGenerator generator;
  generator.Init(kSampleRate);
  Random::Seed(1234567);
  for (int i = 0; i < kSampleRate * 10; ++i) {
    const int phase = period ? i % period : 1;
    GateFlags flags = !period ? GATE_FLAG_LOW
        : (phase == 0 ? GateFlags(GATE_FLAG_RISING | GATE_FLAG_HIGH)
            : (phase < 48 ? GATE_FLAG_HIGH : GATE_FLAG_LOW));
    TriggerGenerator::Output o;
    generator.Render(state, &flags, density, 0, 0, &o, 1);
    trigger[i] = o.trigger;
  }
}

void TestFineDensityEndsPatched() {
  test_checker.Start("TestFineDensityEndsPatched");
  static bool stock[kSampleRate * 10];
  static bool fine[kSampleRate * 10];
  // Sync, Add and Ignore run the free clock, which follows the option.
  const SeedButtonState free_running[] = {
    SEED_BUTTON_STATE_SYNC, SEED_BUTTON_STATE_ADD, SEED_BUTTON_STATE_IGNORE
  };
  // Ten seconds between edges, then one a second.
  const int periods[] = { 0, kSampleRate };
  for (int j = 0; j < 3; ++j) {
    for (int p = 0; p < 2; ++p) {
      int count[2] = { 0, 0 };
      for (int on = 0; on < 2; ++on) {
        TriggerGenerator::set_fine_density_ends(on);
        Latched(free_running[j], 0.24f, periods[p], stock);
        for (int i = 0; i < kSampleRate * 10; ++i) {
          count[on] += stock[i];
        }
      }
      CHECK(count[0] > 0 && count[1] > count[0] * 3);
    }
  }
  // A patched, latched SEED in clock divider mode does not.
  const float densities[] = { 0.0f, 0.24f, 0.76f, 1.0f };
  for (int j = 0; j < 4; ++j) {
    TriggerGenerator::set_fine_density_ends(false);
    Latched(SEED_BUTTON_STATE_LOCKED, densities[j], 480, stock);
    TriggerGenerator::set_fine_density_ends(true);
    Latched(SEED_BUTTON_STATE_LOCKED, densities[j], 480, fine);
    int count = 0;
    for (int i = 0; i < kSampleRate * 10; ++i) {
      CHECK(stock[i] == fine[i]);
      count += stock[i];
    }
    CHECK(count > 0);
  }
  TriggerGenerator::set_fine_density_ends(false);
}

void TestClockedNoonSilence() {
  test_checker.Start("TestClockedNoonSilence");
  TriggerGenerator generator;
  generator.Init(kSampleRate);
  for (int i = 0; i < kSampleRate; ++i) {
    GateFlags flags = i % 100 == 0
        ? GATE_FLAG_HIGH | GATE_FLAG_RISING : GATE_FLAG_LOW;
    TriggerGenerator::Output o;
    generator.Render(SEED_BUTTON_STATE_LOCKED, &flags, 0.5f, 0, 0, &o, 1);
    CHECK(!o.trigger && !o.gate);
  }
}

void TestClockProbability() {
  test_checker.Start("TestClockProbability");
  const float densities[] = { 0.52f, 0.65f, 0.8f, 0.95f, 1.0f };
  for (int j = 0; j < 5; ++j) {
    TriggerGenerator generator;
    generator.Init(kSampleRate);
    Random::Seed(1234567);
    int accepted = 0;
    const int trials = 4000;
    const int period = 1200;
    for (int i = 0; i < trials * period; ++i) {
      GateFlags flags = i % period ? GATE_FLAG_LOW
          : GATE_FLAG_HIGH | GATE_FLAG_RISING;
      TriggerGenerator::Output o;
      generator.Render(SEED_BUTTON_STATE_LOCKED, &flags, densities[j],
          0, 0, &o, 1);
      if (o.trigger) {
        ++accepted;
      }
      CHECK(!o.trigger || i % period == 0);
    }
    const float root = (densities[j] - 0.52f) * 2.15f;
    const float probability = std::min(root * root, 1.0f);
    // Six binomial standard deviations, plus endpoint rounding.
    const float tolerance = 6.0f * sqrtf(trials * probability *
        (1.0f - probability)) + 2.0f;
    CHECK(fabsf(accepted - trials * probability) <= tolerance);
  }
}

void TestClockDivisions() {
  test_checker.Start("TestClockDivisions");
  const int divisions[] = { 1, 2, 3, 4, 6, 8, 12, 16 };
  for (int j = 0; j < 8; ++j) {
    TriggerGenerator generator;
    generator.Init(kSampleRate);
    const float density = (float(j) + 0.5f) / (8.0f * 2.15f);
    for (int i = 0; i < 48 * 2000; ++i) {
      const int tick = i / 2000;
      const int phase = i % 2000;
      GateFlags flags = phase == 0 ? GATE_FLAG_HIGH | GATE_FLAG_RISING
          : phase < 100 ? GATE_FLAG_HIGH : GATE_FLAG_LOW;
      TriggerGenerator::Output o;
      generator.Render(SEED_BUTTON_STATE_LOCKED, &flags, density,
          0, 0, &o, 1);
      CHECK(o.trigger == (phase == 0 && tick % divisions[j] == 0));
      CHECK(o.gate == (phase < 100 && tick % divisions[j] == 0));
      CHECK(o.regularity == 1.0f);
    }
  }
}

// A 100 Hz clock that stops leaves no free-running grains (#469).
void TestStoppedAudioRateClock() {
  test_checker.Start("TestStoppedAudioRateClock");
  TriggerGenerator generator;
  generator.Init(kSampleRate);
  int during = 0;
  int after = 0;
  const int kBlockSize = 12;
  for (int frame = 0; frame < 3 * kSampleRate; frame += kBlockSize) {
    GateFlags flags[kBlockSize];
    TriggerGenerator::Output out[kBlockSize];
    for (int i = 0; i < kBlockSize; ++i) {
      const int phase = (frame + i) % 480;
      flags[i] = frame >= kSampleRate ? GATE_FLAG_LOW
          : phase == 0 ? GATE_FLAG_HIGH | GATE_FLAG_RISING
          : phase < 240 ? GATE_FLAG_HIGH : GATE_FLAG_LOW;
    }
    generator.Render(SEED_BUTTON_STATE_LOCKED, flags, 1.0f, 0, 0, out,
        kBlockSize);
    for (int i = 0; i < kBlockSize; ++i) {
      if (frame < kSampleRate) {
        during += out[i].trigger;
      } else if (frame >= kSampleRate + kSampleRate / 10) {
        after += out[i].trigger;
      }
    }
  }
  CHECK(during >= 95 && during <= 101);
  CHECK(after == 0);
  // A clock that stops high leaves no gate held on either (#491).
  generator.Init(kSampleRate);
  int gates = 0;
  for (int frame = 0; frame < 2 * kSampleRate; frame += kBlockSize) {
    GateFlags flags[kBlockSize];
    TriggerGenerator::Output out[kBlockSize];
    for (int i = 0; i < kBlockSize; ++i) {
      const int phase = (frame + i) % 480;
      flags[i] = frame >= kSampleRate ? GATE_FLAG_HIGH
          : phase == 0 ? GATE_FLAG_HIGH | GATE_FLAG_RISING
          : phase < 240 ? GATE_FLAG_HIGH : GATE_FLAG_LOW;
    }
    generator.Render(SEED_BUTTON_STATE_LOCKED, flags, 1.0f, 0, 0, out,
        kBlockSize);
    for (int i = 0; i < kBlockSize; ++i) {
      if (frame >= kSampleRate + kSampleRate / 10) {
        gates += out[i].gate || out[i].trigger;
      }
    }
  }
  CHECK(gates == 0);
  // Unlatched, or in Ignore, soon after the clock stops low or high, then
  // latched again with no edge: no grain or gate from the old clock (#491).
  const SeedButtonState away[] = {
    SEED_BUTTON_STATE_OFF, SEED_BUTTON_STATE_IGNORE };
  for (int state = 0; state < 2; ++state) {
    for (int high = 0; high < 2; ++high) {
      generator.Init(kSampleRate);
      after = 0;
      for (int frame = 0; frame < 3 * kSampleRate; frame += kBlockSize) {
        GateFlags flags[kBlockSize];
        TriggerGenerator::Output out[kBlockSize];
        for (int i = 0; i < kBlockSize; ++i) {
          const int phase = (frame + i) % 480;
          flags[i] = frame >= kSampleRate
              ? (high ? GATE_FLAG_HIGH : GATE_FLAG_LOW)
              : phase == 0 ? GATE_FLAG_HIGH | GATE_FLAG_RISING
              : phase < 240 ? GATE_FLAG_HIGH : GATE_FLAG_LOW;
        }
        const bool latched = frame < kSampleRate + 480 ||
            frame >= 2 * kSampleRate;
        generator.Render(
            latched ? SEED_BUTTON_STATE_LOCKED : away[state],
            flags, 1.0f, 0, 0, out, kBlockSize);
        for (int i = 0; i < kBlockSize; ++i) {
          if (frame >= 2 * kSampleRate) {
            after += out[i].trigger || out[i].gate;
          }
        }
      }
      CHECK(after == 0);
    }
  }
}

void TestSeedGateEnable() {
  test_checker.Start("TestSeedGateEnable");
  for (int button = 0; button < 2; ++button) {
    TriggerGenerator generator;
    generator.Init(kSampleRate);
    int count = 0;
    for (int i = 0; i < kSampleRate * 2; ++i) {
      const bool active = i >= 1000 && i < kSampleRate;
      GateFlags flags = active ? GATE_FLAG_HIGH : GATE_FLAG_LOW;
      TriggerGenerator::Output o;
      generator.Render(button && active ? SEED_BUTTON_STATE_ON
          : SEED_BUTTON_STATE_OFF, button ? NULL : &flags,
          0, 0, 0, &o, 1);
      CHECK(active || (!o.trigger && !o.gate));
      if (o.trigger) {
        ++count;
      }
    }
    CHECK(count > 120);
  }
}

void TestManualNoonEdges() {
  test_checker.Start("TestManualNoonEdges");
  for (int button = 0; button < 2; ++button) {
    TriggerGenerator generator;
    generator.Init(kSampleRate);
    int count = 0;
    for (int i = 0; i < 10000; ++i) {
      const bool active = i % 2000 >= 100 && i % 2000 < 1100;
      GateFlags flags = active ? GATE_FLAG_HIGH : GATE_FLAG_LOW;
      TriggerGenerator::Output o;
      generator.Render(button && active ? SEED_BUTTON_STATE_ON
          : SEED_BUTTON_STATE_OFF, button ? NULL : &flags,
          0.5f, 0, 0, &o, 1);
      CHECK(o.trigger == (i % 2000 == 100));
      CHECK(o.gate == active);
      if (o.trigger) {
        ++count;
      }
    }
    CHECK(count == 5);
  }
}

void TestExponentialTriggerFm() {
  test_checker.Start("TestExponentialTriggerFm");
  int shortest, longest;
  const int base = Count(SEED_BUTTON_STATE_LOCKED, 0, 0, 0,
      kSampleRate * 10, &shortest, &longest, false);
  const int octave = Count(SEED_BUTTON_STATE_LOCKED, 0, 0, 0.2f,
      kSampleRate * 10, &shortest, &longest, false);
  CHECK(std::abs(octave - base * 2) <= 2);
}

// Sync is a hard sync (#293): each edge starts a grain and restarts the
// phase, even at the start of a block or on two edges in a row.
void TestSyncBoundaryEdges() {
  test_checker.Start("TestSyncBoundaryEdges");
  for (int consecutive = 0; consecutive < 2; ++consecutive) {
    TriggerGenerator generator;
    generator.Init(kSampleRate);
    GateFlags edges[12] = { };
    edges[0] = GateFlags(GATE_FLAG_HIGH | GATE_FLAG_RISING);
    if (consecutive) {
      edges[1] = edges[0];
    }
    TriggerGenerator::Output out[12];
    generator.Render(SEED_BUTTON_STATE_SYNC, edges, 0.0f, 0, 0, out, 12);
    for (int i = 0; i < 12; ++i) {
      CHECK(std::isfinite(out[i].phase));
      CHECK(out[i].phase > 0.0f);
      CHECK(out[i].trigger == (i == 0 || (consecutive && i == 1)));
      CHECK(out[i].fractional_sample == 0.0f);
      if (i) {
        CHECK(consecutive && i == 1
            ? out[i].phase == out[0].phase
            : out[i].phase > out[i - 1].phase);
      }
    }
  }
}

// Grains in 4 s from a SEED clock with the given period, in 12-sample blocks.
int CountClocked(SeedButtonState state, float density, int period) {
  TriggerGenerator generator;
  generator.Init(kSampleRate);
  Random::Seed(1234567);
  GateFlags previous = GATE_FLAG_LOW;
  int count = 0;
  for (int t = 0; t < kSampleRate * 4; t += 12) {
    GateFlags flags[12];
    for (int i = 0; i < 12; ++i) {
      previous = flags[i] = ExtractGateFlags(previous,
          period && (t + i) % period < period / 2);
    }
    TriggerGenerator::Output out[12];
    generator.Render(state, period ? flags : NULL, density, 0, 0, out, 12);
    for (int i = 0; i < 12; ++i) {
      count += out[i].trigger;
    }
  }
  return count;
}

// A clock faster than DENSITY's rate still plays a grain per edge under Sync
// (#293), noon plays only the edges, and Add keeps its own rate on top.
void TestSyncFasterClock() {
  test_checker.Start("TestSyncFasterClock");
  // About 1.5 Hz free-running against a 4 Hz clock: 16 edges in 4 s.
  const int free = CountClocked(SEED_BUTTON_STATE_LOCKED, 0.40f, 0);
  const int sync = CountClocked(SEED_BUTTON_STATE_SYNC, 0.40f, 12000);
  const int add = CountClocked(SEED_BUTTON_STATE_ADD, 0.40f, 12000);
  const int noon = CountClocked(SEED_BUTTON_STATE_SYNC, 0.5f, 12000);
  printf("4 Hz clock, 4 s: free %d, Sync %d, Add %d, Sync at noon %d\n",
      free, sync, add, noon);
  CHECK(free > 0);
  CHECK(sync == 16);
  CHECK(noon == 16);
  CHECK(add >= 16 + free - 1);
  // A slower clock keeps the free-running grains between its edges.
  CHECK(CountClocked(SEED_BUTTON_STATE_SYNC, 0.30f, 48000) >
      CountClocked(SEED_BUTTON_STATE_SYNC, 0.5f, 48000));
}

// A Sync or Add edge is as regular as a clock, so with no randomness its grain
// is not panned at random (#438). Tape qualities read a block's first frame.
void TestSyncAddEdgeRegularity() {
  test_checker.Start("TestSyncAddEdgeRegularity");
  const SeedButtonState states[2] = {
    SEED_BUTTON_STATE_SYNC, SEED_BUTTON_STATE_ADD
  };
  const float densities[3] = { 0.5f, 0.49f, 0.9f };
  for (int s = 0; s < 2; ++s) {
    for (int d = 0; d < 3; ++d) {
      TriggerGenerator generator;
      generator.Init(kSampleRate);
      GateFlags edges[12] = { };
      edges[5] = GateFlags(GATE_FLAG_HIGH | GATE_FLAG_RISING);
      TriggerGenerator::Output out[12];
      generator.Render(states[s], edges, densities[d], 0, 0, out, 12);
      CHECK(out[5].trigger);
      // The edge's frame, and the first of its pair for the tape qualities.
      CHECK(out[4].regularity == 1.0f && out[5].regularity == 1.0f);
    }
  }
  // Without an edge, Add's random grains keep the knob's regularity.
  for (int s = 0; s < 2; ++s) {
    TriggerGenerator generator;
    generator.Init(kSampleRate);
    GateFlags idle[12] = { };
    TriggerGenerator::Output out[12];
    generator.Render(states[s], idle, 0.9f, 0, 0, out, 12);
    for (int i = 0; i < 12; ++i) {
      CHECK(out[i].regularity == 0.0f);
    }
  }
  // Ignore starts no grain of its own and keeps the knob's regularity.
  TriggerGenerator generator;
  generator.Init(kSampleRate);
  GateFlags edges[12] = { };
  edges[5] = GateFlags(GATE_FLAG_HIGH | GATE_FLAG_RISING);
  TriggerGenerator::Output out[12];
  generator.Render(SEED_BUTTON_STATE_IGNORE, edges, 0.5f, 0, 0, out, 12);
  CHECK(!out[5].trigger && out[5].regularity == 0.0f);
}

// Hours without an edge keep the divider's interval arithmetic in range (#451).
void TestLongGapCounters() {
  test_checker.Start("TestLongGapCounters");
  // The patched divider, and manual taps at noon.
  const SeedButtonState states[2] = {
    SEED_BUTTON_STATE_LOCKED, SEED_BUTTON_STATE_OFF
  };
  const float densities[2] = { 0.2f, 0.5f };
  for (int s = 0; s < 2; ++s) {
    TriggerGenerator generator;
    generator.Init(kSampleRate);
    GateFlags idle[12];
    for (int i = 0; i < 12; ++i) {
      idle[i] = GATE_FLAG_LOW;
    }
    TriggerGenerator::Output out[12];
    // Seeded as after 12.4 h at 48 kHz, just short of the signed wrap.
    generator.elapsed_since_last_pulse_ = INT_MAX - 6;
    generator.Render(states[s], idle, densities[s], 0, 0, out, 12);
    CHECK(generator.elapsed_since_last_pulse_ <= (1 << 29) - 256 + 12);
    GateFlags edges[12];
    for (int i = 0; i < 12; ++i) {
      edges[i] = i == 0 ? GateFlags(GATE_FLAG_HIGH | GATE_FLAG_RISING)
          : GATE_FLAG_HIGH;
    }
    generator.Render(states[s], edges, densities[s], 0, 0, out, 12);
    CHECK(generator.divider_reset_interval_ > 0);
    CHECK(generator.pulse_count_ == 1 || s == 1);
  }
  // Gaps keep their stock interval (an hour sets four); after an hour, a gap
  // of hours still resynchronizes the divider.
  TriggerGenerator generator;
  generator.Init(kSampleRate);
  generator.elapsed_since_last_pulse_ = 1 << 26;
  GateFlags edge = GateFlags(GATE_FLAG_HIGH | GATE_FLAG_RISING);
  GateFlags low = GATE_FLAG_LOW;
  TriggerGenerator::Output out;
  generator.Render(SEED_BUTTON_STATE_LOCKED, &edge, 0.2f, 0, 0, &out, 1);
  CHECK(generator.divider_reset_interval_ == 4 * (1 << 26));
  generator.elapsed_since_last_pulse_ = 60 * 60 * kSampleRate;
  generator.Render(SEED_BUTTON_STATE_LOCKED, &edge, 0.2f, 0, 0, &out, 1);
  CHECK(generator.divider_reset_interval_ == 4 * 60 * 60 * kSampleRate);
  generator.pulse_count_ = 5;
  generator.elapsed_since_last_pulse_ = INT_MAX - 6;
  generator.Render(SEED_BUTTON_STATE_LOCKED, &low, 0.2f, 0, 0, &out, 1);
  generator.Render(SEED_BUTTON_STATE_LOCKED, &edge, 0.2f, 0, 0, &out, 1);
  CHECK(generator.pulse_count_ == 1);
}

int main() {
  TestSyncAddEdgeRegularity();
  TestLongGapCounters();
  TestSyncBoundaryEdges();
  TestSyncFasterClock();
  TestDensityModulation();
  TestLatchedNoonSilence();
  TestRegularDensityRate();
  TestRandomDensityRate();
  TestFineDensityEnds();
  TestFineDensityEndsPatched();
  TestClockedNoonSilence();
  TestClockProbability();
  TestClockDivisions();
  TestStoppedAudioRateClock();
  TestSeedGateEnable();
  TestManualNoonEdges();
  TestExponentialTriggerFm();
  return test_checker.failures() ? 1 : 0;
}
