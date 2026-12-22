// Copyright 2026 Insolent Construct.
//
// Author: Insolent Construct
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
// Resonestor pitch, decay, burst, FREEZE and level at every rate.

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "stmlib/utils/random.h"

#include "beads/dsp/resonestor.h"
#include "beads/test/test_checker.h"

using namespace beads;
using namespace stmlib;

const int kRates[] = { 48000, 32000, 24000 };
const float kBase = 261.626f;

// Canaries on both sides of the delay memory.
float storage[kResonestorBufferSize + 2];

// One block with a held SEED and FREEZE.
void Block(Resonestor* r, const Resonestor::Controls& c, bool trigger,
    bool freeze, const FloatFrame* in, FloatFrame* out, size_t size) {
  bool triggers[12];
  bool freezes[12];
  std::fill(&triggers[0], &triggers[size], trigger);
  std::fill(&freezes[0], &freezes[size], freeze);
  r->Process(c, triggers, freezes, in, out, size);
}

// Controls at which a single voice rings: FEEDBACK 0 keeps the combs
// harmonic, SIZE 0 tunes all four together.
Resonestor::Controls Defaults() {
  Resonestor::Controls c = {
      0.0f, 0.0f, 0.8f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f };
  return c;
}

struct Scene {
  Resonestor::Controls controls;
  double seconds;
  // A one-block trigger at these times, in seconds; negative for none.
  double first_trigger;
  double second_trigger;
  double freeze_from;
  // Pitch from the second trigger or from move_at on.
  float second_pitch;
  double move_at;
  float noise;  // Input noise peak.
  float left;  // Gains of the noise on each input.
  float right;
};

Scene DefaultScene() {
  Scene s = { Defaults(), 2.0, 0.01, -1.0, -1.0, 0.0f, -1.0, 0.0f, 1.0f, 1.0f };
  return s;
}

std::vector<FloatFrame> Render(int rate, const Scene& s) {
  Random::Seed(0x21);
  storage[0] = storage[kResonestorBufferSize + 1] = 1234.0f;
  Resonestor r;
  r.Init(&storage[1], float(rate));
  const int size = rate / 4000;  // 6, 8 or 12 frames.
  const int length = int(s.seconds * rate);
  std::vector<FloatFrame> out;
  out.reserve(length + size);
  uint32_t noise = 1;
  bool first = false;
  bool second = false;
  for (int n = 0; n < length; n += size) {
    FloatFrame in[12];
    FloatFrame o[12];
    Resonestor::Controls c = s.controls;
    const double t = double(n) / rate;
    bool trigger = false;
    if (!first && s.first_trigger >= 0.0 && t >= s.first_trigger) {
      first = trigger = true;
    } else if (!second && s.second_trigger >= 0.0 && t >= s.second_trigger) {
      second = trigger = true;
    }
    if (second || (s.move_at >= 0.0 && t >= s.move_at)) {
      c.pitch = s.second_pitch;
    }
    const bool freeze = s.freeze_from >= 0.0 && t >= s.freeze_from;
    for (int i = 0; i < size; ++i) {
      noise = noise * 1664525 + 1013904223;
      const float x = s.noise * (float(noise >> 8) / 8388608.0f - 1.0f);
      in[i].l = s.left * x;
      in[i].r = s.right * x;
    }
    Block(&r, c, trigger, freeze, in, o, size);
    for (int i = 0; i < size; ++i) {
      out.push_back(o[i]);
    }
  }
  CHECK(storage[0] == 1234.0f);
  CHECK(storage[kResonestorBufferSize + 1] == 1234.0f);
  for (size_t i = 0; i < out.size(); ++i) {
    if (!std::isfinite(out[i].l) || !std::isfinite(out[i].r)) {
      CHECK(std::isfinite(out[i].l) && std::isfinite(out[i].r));
      break;
    }
  }
  return out;
}

double Rms(const std::vector<FloatFrame>& x, int rate, double from,
    double to) {
  double sum = 0.0;
  const size_t a = size_t(from * rate);
  const size_t b = std::min(size_t(to * rate), x.size());
  for (size_t i = a; i < b; ++i) {
    sum += double(x[i].l) * x[i].l + double(x[i].r) * x[i].r;
  }
  return sqrt(sum / (2.0 * double(b - a)));
}

double Peak(const std::vector<FloatFrame>& x) {
  double peak = 0.0;
  for (size_t i = 0; i < x.size(); ++i) {
    peak = std::max(peak, double(fabsf(x[i].l)));
    peak = std::max(peak, double(fabsf(x[i].r)));
  }
  return peak;
}

double Db(double x) {
  return 20.0 * log10(x + 1e-12);
}

// Magnitude of one frequency over half a second, Hann windowed.
double Magnitude(const std::vector<FloatFrame>& x, int rate, double from,
    double f) {
  const size_t a = size_t(from * rate);
  const size_t n = size_t(rate / 2);
  double re = 0.0;
  double im = 0.0;
  for (size_t i = 0; i < n; ++i) {
    const double w = 0.5 - 0.5 * cos(2.0 * M_PI * i / n);
    const double s = w * (x[a + i].l + x[a + i].r);
    re += s * cos(2.0 * M_PI * f * i / rate);
    im += s * sin(2.0 * M_PI * f * i / rate);
  }
  return sqrt(re * re + im * im) / double(n);
}

// Error in cents of the strongest partial within a semitone of the target.
double CentsError(const std::vector<FloatFrame>& x, int rate, double from,
    double target) {
  double best = 0.0;
  double cents = 0.0;
  for (double c = -100.0; c <= 100.0; c += 0.5) {
    const double m = Magnitude(x, rate, from, target * pow(2.0, c / 1200.0));
    if (m > best) {
      best = m;
      cents = c;
    }
  }
  return cents;
}

void TestPitch() {
  test_checker.Start("TestPitch");
  const float pitches[] = { -24.0f, -12.0f, 0.0f, 7.0f, 12.0f, 24.0f };
  const float dampings[] = { 0.0f, 0.15f, 0.3f, 0.5f, 0.75f };
  for (size_t d = 0; d < 5; ++d) {
    for (size_t i = 0; i < 3; ++i) {
      printf("pitch SHAPE %.2f, %d Hz, cents:", dampings[d], kRates[i]);
      for (size_t p = 0; p < 6; ++p) {
        Scene s = DefaultScene();
        // The first trigger moves to voice 0: both voices get the pitch.
        s.controls.pitch = pitches[p];
        s.controls.damping = dampings[d];
        s.controls.decay = 0.9f;
        const std::vector<FloatFrame> x = Render(kRates[i], s);
        const double target = kBase * pow(2.0, pitches[p] / 12.0);
        const double cents = CentsError(x, kRates[i], 0.1, target);
        printf(" %+.0f:%+.1f", pitches[p], cents);
        if (d >= 2) {
          CHECK(fabs(cents) < 15.0);
        }
      }
      printf("\n");
    }
  }
}

// Seconds after the trigger until the level stays 40 dB under its first 0.1 s.
double DecayTime(const std::vector<FloatFrame>& x, int rate, double seconds) {
  const double start = Rms(x, rate, 0.01, 0.11);
  double last = 0.0;
  for (double t = 0.01; t + 0.05 <= seconds; t += 0.05) {
    if (Rms(x, rate, t, t + 0.05) > start * 0.01) {
      last = t + 0.05;
    }
  }
  return last;
}

void TestDecay() {
  test_checker.Start("TestDecay");
  const float decays[] = { 0.0f, 0.3f, 0.5f, 0.6f, 0.7f, 0.8f, 0.95f, 1.0f };
  for (size_t i = 0; i < 3; ++i) {
    printf("decay %d Hz, DENSITY:seconds to -40 dB (12 = all):", kRates[i]);
    double previous = 0.0;
    double level = 0.0;
    for (size_t d = 0; d < 8; ++d) {
      Scene s = DefaultScene();
      s.seconds = 12.0;
      s.controls.decay = decays[d];
      const std::vector<FloatFrame> x = Render(kRates[i], s);
      const double t = DecayTime(x, kRates[i], s.seconds);
      printf(" %.2f:%.2f", decays[d], t);
      CHECK(t >= previous - 0.06);
      previous = t;
      level = Db(Rms(x, kRates[i], 11.0, 12.0)) -
          Db(Rms(x, kRates[i], 1.0, 2.0));
    }
    printf("; full CW, 11 s against 1 s: %+.1f dB\n", level);
    CHECK(previous > 11.0);
    CHECK(level > -12.0 && level < 6.0);
  }
}

// The burst is heard across the whole TIME knob, at low and high notes.
void TestBurst() {
  test_checker.Start("TestBurst");
  const float times[] = { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f };
  const float pitches[] = { -24.0f, 0.0f, 24.0f };
  for (size_t i = 0; i < 3; ++i) {
    Scene quiet = DefaultScene();
    quiet.first_trigger = -1.0;
    const double silent = Peak(Render(kRates[i], quiet));
    printf("burst %d Hz, no trigger peak %g\n", kRates[i], silent);
    CHECK(silent < 1e-4);
    for (size_t p = 0; p < 3; ++p) {
      printf("burst %d Hz, pitch %+.0f, TIME:peak/rms dB:", kRates[i],
          pitches[p]);
      for (size_t t = 0; t < 5; ++t) {
        Scene s = DefaultScene();
        s.controls.burst = times[t];
        s.controls.pitch = pitches[p];
        const std::vector<FloatFrame> x = Render(kRates[i], s);
        const double rms = Db(Rms(x, kRates[i], 0.01, 0.51));
        printf(" %.2f:%.1f/%.1f", times[t], Db(Peak(x)), rms);
        CHECK(rms > -40.0);
      }
      printf("\n");
    }
  }
}

void TestFreeze() {
  test_checker.Start("TestFreeze");
  for (size_t i = 0; i < 3; ++i) {
    const int rate = kRates[i];
    const double held_note = kBase;
    const double new_note = kBase * pow(2.0, 6.0 / 12.0);
    // A note, then FREEZE, then a trigger at another pitch: both ring.
    Scene s = DefaultScene();
    s.seconds = 3.0;
    s.controls.decay = 0.9f;
    s.freeze_from = 0.5;
    s.second_trigger = 1.0;
    s.second_pitch = 6.0f;
    const std::vector<FloatFrame> frozen = Render(rate, s);
    const double held = Magnitude(frozen, rate, 1.1, held_note);
    const double added = Magnitude(frozen, rate, 1.1, new_note);
    printf("freeze %d Hz: held note %.1f dB, new note %.1f dB\n",
        rate, Db(held), Db(added));
    CHECK(held > 1e-4);
    CHECK(added > 1e-4);
    // The held voice keeps its pitch while PITCH moves; without FREEZE it
    // follows the knob.
    s.second_trigger = -1.0;
    s.move_at = 1.0;
    const double kept = Magnitude(Render(rate, s), rate, 1.1, held_note);
    s.freeze_from = -1.0;
    const double moved = Magnitude(Render(rate, s), rate, 1.1, held_note);
    printf("freeze %d Hz, PITCH moved: held note %.1f dB, without FREEZE "
        "%.1f dB\n", rate, Db(kept), Db(moved));
    CHECK(kept > 4.0 * moved);
  }
}

void TestLevel() {
  test_checker.Start("TestLevel");
  const float decays[] = { 0.5f, 0.8f, 1.0f };
  for (size_t i = 0; i < 3; ++i) {
    printf("level %d Hz, peak dBFS before the limiter:", kRates[i]);
    for (size_t d = 0; d < 3; ++d) {
      Scene s = DefaultScene();
      s.seconds = 4.0;
      s.controls.decay = decays[d];
      const double strike = Db(Peak(Render(kRates[i], s)));
      s.first_trigger = -1.0;
      s.noise = 1.0f;
      const double noise = Db(Peak(Render(kRates[i], s)));
      printf(" DENSITY %.1f strike %.1f noise %.1f;", decays[d], strike,
          noise);
      CHECK(strike < 18.0 && noise < 18.0);
    }
    // DRY/WET fully CCW is the input alone.
    printf("\n");
    Scene dry = DefaultScene();
    dry.controls.mix = 0.0f;
    dry.noise = 0.5f;
    const std::vector<FloatFrame> x = Render(kRates[i], dry);
    CHECK(Peak(x) <= 0.5 && Peak(x) > 0.49);
  }
}

// A trigger's controls go to the voice it starts, from its first block, and
// the ringing voice keeps its own.
void TestNewVoice() {
  test_checker.Start("TestNewVoice");
  for (size_t i = 0; i < 3; ++i) {
    Resonestor r;
    r.Init(&storage[1], float(kRates[i]));
    FloatFrame in[12] = { };
    FloatFrame out[12];
    Resonestor::Controls c = Defaults();
    c.pitch = -24.0f;
    Block(&r, c, true, false, in, out, 12);
    const float low = 4.0f * float(kRates[i]) / kBase;
    CHECK(r.voice() == 1);
    CHECK(r.tap(0) > 0.9f * low && r.tap(0) <= low);
    Block(&r, c, false, false, in, out, 12);
    c.pitch = 0.0f;
    Block(&r, c, true, false, in, out, 12);
    CHECK(r.voice() == 0);
    CHECK(r.tap(0) < 0.3f * low);
  }
}

// Input on one side only excites the sounding voice, whichever it is.
void TestOneSide() {
  test_checker.Start("TestOneSide");
  for (size_t i = 0; i < 3; ++i) {
    for (int voice = 0; voice < 2; ++voice) {
      for (int side = 0; side < 2; ++side) {
        Scene s = DefaultScene();
        s.first_trigger = voice ? 0.01 : -1.0;
        s.controls.decay = 0.5f;
        // Noise well after the burst of the trigger.
        Scene quiet = s;
        s.noise = 0.5f;
        s.left = side ? 1.0f : 0.0f;
        s.right = side ? 0.0f : 1.0f;
        const double with = Rms(Render(kRates[i], s), kRates[i], 1.0, 2.0);
        const double without = Rms(Render(kRates[i], quiet), kRates[i], 1.0,
            2.0);
        CHECK(with > 2.0 * without && with > 0.01);
      }
    }
  }
}

// Every tap leaves its Hermite reads inside its own line.
void TestTaps() {
  test_checker.Start("TestTaps");
  for (size_t i = 0; i < 3; ++i) {
    Resonestor r;
    r.Init(&storage[1], float(kRates[i]));
    float low = 1e9f;
    float high = 0.0f;
    for (int pitch = -96; pitch <= 96; pitch += 6) {
      for (int chord = 0; chord <= 16; ++chord) {
        for (int damping = 0; damping <= 4; ++damping) {
          Resonestor::Controls c = Defaults();
          c.pitch = float(pitch);
          c.chord = float(chord) / 16.0f;
          c.damping = 0.25f * damping;
          c.harmonics = 1.0f;
          FloatFrame in[12] = { };
          FloatFrame out[12];
          Block(&r, c, false, false, in, out, 12);
          for (int p = 0; p < 4; ++p) {
            low = std::min(low, std::min(r.tap(p), r.harmonic_tap(p)));
            high = std::max(high, std::max(r.tap(p), r.harmonic_tap(p)));
          }
        }
      }
    }
    printf("taps %d Hz: %.2f to %.2f samples\n", kRates[i], low, high);
    CHECK(low >= 2.0f);
    CHECK(high <= float(kResonestorMaxComb - 3));
  }
}

// Each SEED and FREEZE edge inside a block counts.
void TestEdges() {
  test_checker.Start("TestEdges");
  Resonestor r;
  r.Init(&storage[1], 48000.0f);
  const Resonestor::Controls c = Defaults();
  FloatFrame in[12] = { };
  FloatFrame out[12];
  bool trigger[12] = { };
  bool freeze[12] = { };
  trigger[1] = trigger[4] = trigger[7] = true;
  r.Process(c, trigger, freeze, in, out, 12);
  CHECK(r.voice() == 1);
  trigger[7] = false;
  r.Process(c, trigger, freeze, in, out, 12);
  CHECK(r.voice() == 1);
  std::fill(trigger, trigger + 12, false);
  freeze[5] = true;
  r.Process(c, trigger, freeze, in, out, 12);
  CHECK(r.voice() == 0);
}

// A held button or jack masks neither the other's edges, and both rising
// together pluck once.
void TestButtonAndJack() {
  test_checker.Start("TestButtonAndJack");
  Resonestor r;
  r.Init(&storage[1], 48000.0f);
  Resonestor::Controls c = Defaults();
  FloatFrame in[12] = { };
  FloatFrame out[12];
  c.button = true;
  Block(&r, c, false, false, in, out, 12);
  CHECK(r.voice() == 1);
  Block(&r, c, true, false, in, out, 12);
  CHECK(r.voice() == 0);
  c.button = false;
  Block(&r, c, true, false, in, out, 12);
  CHECK(r.voice() == 0);
  c.button = true;
  Block(&r, c, true, false, in, out, 12);
  CHECK(r.voice() == 1);
  c.button = false;
  Block(&r, c, false, false, in, out, 12);
  c.button = true;
  Block(&r, c, true, false, in, out, 12);
  CHECK(r.voice() == 0);
}

// While a pulse is on its way the sounding voice keeps its pitch, and the
// edge gives the new voice the pitch of that moment.
void TestHeldTuning() {
  test_checker.Start("TestHeldTuning");
  Resonestor r;
  r.Init(&storage[1], 48000.0f);
  Resonestor::Controls c = Defaults();
  FloatFrame in[12] = { };
  FloatFrame out[12];
  c.pitch = -24.0f;
  Block(&r, c, true, false, in, out, 12);
  const float low = r.tap(0);
  Block(&r, c, false, false, in, out, 12);
  c.pitch = 0.0f;
  c.hold_tuning = true;
  Block(&r, c, false, false, in, out, 12);
  CHECK(r.tap(0) == low);
  bool trigger[12] = { };
  bool freeze[12] = { };
  std::fill(trigger + 5, trigger + 12, true);
  r.Process(c, trigger, freeze, in, out, 12);
  CHECK(r.voice() == 0);
  CHECK(r.tap(0) < 0.3f * low);
}

// Coefficients are computed once per voice in a block, however many edges.
void TestEdgeCost() {
  test_checker.Start("TestEdgeCost");
  Resonestor r;
  r.Init(&storage[1], 48000.0f);
  const Resonestor::Controls c = Defaults();
  FloatFrame in[12] = { };
  FloatFrame out[12];
  bool trigger[12];
  bool freeze[12];
  for (int block = 0; block < 8; ++block) {
    for (int i = 0; i < 12; ++i) {
      trigger[i] = i & 1;
      freeze[i] = (i + block) & 2;
    }
    const int before = r.configurations();
    r.Process(c, trigger, freeze, in, out, 12);
    CHECK(r.configurations() - before >= 1);
    CHECK(r.configurations() - before <= 2);
  }
}

// DRY/WET ramps over a block instead of stepping. The wet signal does not
// depend on it, so a twin fully wet gives it.
void TestMixRamp() {
  test_checker.Start("TestMixRamp");
  static float twin_storage[kResonestorBufferSize];
  Resonestor r;
  Resonestor twin;
  r.Init(&storage[1], 48000.0f);
  twin.Init(twin_storage, 48000.0f);
  Resonestor::Controls wet = Defaults();
  Resonestor::Controls dry = Defaults();
  dry.mix = 0.0f;
  FloatFrame in[12];
  FloatFrame out[12];
  FloatFrame reference[12];
  for (int i = 0; i < 12; ++i) {
    in[i].l = in[i].r = 0.5f;
  }
  for (int block = 0; block < 100; ++block) {
    Block(&r, dry, false, false, in, out, 12);
    Block(&twin, wet, false, false, in, reference, 12);
  }
  CHECK(fabsf(out[11].l - 0.5f) < 1e-6f);
  Block(&r, wet, false, false, in, out, 12);
  Block(&twin, wet, false, false, in, reference, 12);
  CHECK(fabsf(reference[0].l - 0.5f) > 0.1f);
  for (int i = 0; i < 12; ++i) {
    const float m = float(i + 1) / 12.0f;
    CHECK(fabsf(out[i].l - (0.5f + (reference[i].l - 0.5f) * m)) < 1e-5f);
  }
}

// Six octaves up, where a period is a few samples, a pluck is still heard.
void TestShortBurst() {
  test_checker.Start("TestShortBurst");
  const float times[] = { 0.0f, 0.5f, 1.0f };
  for (size_t i = 0; i < 3; ++i) {
    printf("burst %d Hz, pitch +72, TIME:peak dB:", kRates[i]);
    for (size_t t = 0; t < 3; ++t) {
      Scene s = DefaultScene();
      s.controls.pitch = 72.0f;
      s.controls.burst = times[t];
      const double peak = Peak(Render(kRates[i], s));
      printf(" %.2f:%.1f", times[t], Db(peak));
      CHECK(peak > 1e-3);
    }
    printf("\n");
  }
}

int main(void) {
  TestShortBurst();
  TestNewVoice();
  TestOneSide();
  TestTaps();
  TestEdges();
  TestButtonAndJack();
  TestHeldTuning();
  TestEdgeCost();
  TestMixRamp();
  TestPitch();
  TestDecay();
  TestBurst();
  TestFreeze();
  TestLevel();
  if (test_checker.failures()) {
    printf("%d failures.\n", test_checker.failures());
    return 1;
  }
  printf("All resonestor tests passed.\n");
  return 0;
}
