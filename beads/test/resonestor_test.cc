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
  const bool notice[12] = { };
  std::fill(&triggers[0], &triggers[size], trigger);
  std::fill(&freezes[0], &freezes[size], freeze);
  r->Process(c, triggers, notice, freezes, in, out, size);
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
      // DENSITY 0 has no feedback: what is timed there is the band-pass filter
      // settling after the burst, not the combs.
      if (d != 1) {
        CHECK(t >= previous - 0.06);
      }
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
  const bool notice[12] = { };
  trigger[1] = trigger[4] = trigger[7] = true;
  r.Process(c, trigger, notice, freeze, in, out, 12);
  CHECK(r.voice() == 1);
  trigger[7] = false;
  r.Process(c, trigger, notice, freeze, in, out, 12);
  CHECK(r.voice() == 1);
  std::fill(trigger, trigger + 12, false);
  freeze[5] = true;
  r.Process(c, trigger, notice, freeze, in, out, 12);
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
  const bool notice[12] = { };
  std::fill(trigger + 5, trigger + 12, true);
  r.Process(c, trigger, notice, freeze, in, out, 12);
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
  const bool notice[12] = { };
  for (int block = 0; block < 8; ++block) {
    for (int i = 0; i < 12; ++i) {
      trigger[i] = i & 1;
      freeze[i] = (i + block) & 2;
    }
    const int before = r.configurations();
    r.Process(c, trigger, notice, freeze, in, out, 12);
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

// A resonator in a buffer of its own, for the tests that drive it sample by
// sample.
struct Bench {
  float memory[kResonestorBufferSize];
  Resonestor r;
  Resonestor::Controls c;
  int rate;
  int size;
  int n;  // Samples rendered.
  bool freeze;
  std::vector<FloatFrame> out;
  std::vector<Resonestor::Trace> trace;

  void Init(int sample_rate) {
    Random::Seed(0x21);
    rate = sample_rate;
    size = rate / 4000;
    n = 0;
    freeze = false;
    c = Defaults();
    r.Init(memory, float(rate));
    out.clear();
    trace.clear();
  }

  // One block. trigger_at and freeze_to_at are samples in it, or negative.
  void Block(const FloatFrame* in, int trigger_at = -1, int flip_at = -1,
      int notice_from = -1, int notice_to = 0) {
    bool triggers[12] = { };
    bool freezes[12] = { };
    bool notice[12] = { };
    FloatFrame silence[12] = { };
    FloatFrame o[12];
    for (int i = 0; i < size; ++i) {
      triggers[i] = trigger_at >= 0 && i >= trigger_at;
      freezes[i] = flip_at >= 0 && i >= flip_at ? !freeze : freeze;
      notice[i] = i >= notice_from && notice_from >= 0 && i < notice_to;
    }
    if (flip_at >= 0) {
      freeze = !freeze;
    }
    const size_t before = trace.size();
    trace.resize(before + size);
    r.set_trace(&trace[before]);
    r.Process(c, triggers, notice, freezes, in ? in : silence, o, size);
    r.set_trace(NULL);
    out.insert(out.end(), o, o + size);
    n += size;
  }

  void Run(double seconds) {
    for (int i = 0; i < int(seconds * rate) / size; ++i) {
      Block(NULL);
    }
  }

  // A sine or noise on both inputs.
  void Drive(double seconds, double frequency, float level, bool noise) {
    uint32_t state = 1;
    for (int i = 0; i < int(seconds * rate) / size; ++i) {
      FloatFrame in[12];
      for (int j = 0; j < size; ++j) {
        state = state * 1664525 + 1013904223;
        const float x = noise
            ? float(state >> 8) / 8388608.0f - 1.0f
            : float(sin(2.0 * M_PI * frequency * (n + j) / rate));
        in[j].l = in[j].r = level * x;
      }
      Block(in);
    }
  }

  void Pluck() {
    Block(NULL, 0);
    Block(NULL);
  }

  // A jack pulse whose edge is at sample `edge` of the next block: notice
  // from there, the pluck 2.5 ms less one sample later, as the firmware has
  // it.
  void DelayedPulse(int edge, int extra_edge = -1) {
    const int delay = 10 * size - 1;
    const int first = edge;
    const int second = extra_edge < 0 ? -1 : extra_edge;
    const int last = (second < 0 ? first : second) + delay;
    for (int block = 0; block * size <= last; ++block) {
      const int base = block * size;
      const int from = std::max(first - base, 0);
      const int to = std::min(
          (second < 0 || second > first + delay ? first + delay : second +
              delay) - base, size);
      int trigger_at = -1;
      if (first + delay >= base && first + delay < base + size) {
        trigger_at = first + delay - base;
      }
      if (second >= 0 && second + delay >= base && second + delay < base + size) {
        trigger_at = second + delay - base;
      }
      Block(NULL, trigger_at, -1, to > from ? from : -1, to);
    }
  }
};

Bench a_bench;
Bench b_bench;

float Pitch(double frequency) {
  return float(12.0 * log2(frequency / kBase));
}

// The comb's decay is Parasites' 20 d^27 a second.
void TestDecayRate() {
  test_checker.Start("TestDecayRate");
  for (size_t i = 0; i < 3; ++i) {
    Scene s = DefaultScene();
    s.seconds = 3.0;
    const std::vector<FloatFrame> x = Render(kRates[i], s);
    const double fall = Db(Magnitude(x, kRates[i], 1.0, kBase)) -
        Db(Magnitude(x, kRates[i], 2.0, kBase));
    printf("decay rate %d Hz at DENSITY 0.8: %.1f dB a second\n",
        kRates[i], fall);
    CHECK(fabs(fall - 16.7) < 2.0);
  }
}

// Magnitude of one frequency over the last half second of the left output.
double Tail(const std::vector<FloatFrame>& x, int rate, double f) {
  const size_t n = size_t(rate / 2);
  const size_t a = x.size() - n;
  double re = 0.0;
  double im = 0.0;
  for (size_t i = 0; i < n; ++i) {
    const double w = 0.5 - 0.5 * cos(2.0 * M_PI * i / n);
    re += w * x[a + i].l * cos(2.0 * M_PI * f * i / rate);
    im += w * x[a + i].l * sin(2.0 * M_PI * f * i / rate);
  }
  return sqrt(re * re + im * im) / double(n);
}

// A high tone into combs at a third or a fifth of it: nothing folds to 3 kHz,
// with the duck idle or holding the level.
void TestAlias() {
  test_checker.Start("TestAlias");
  const struct {
    int rate;
    double in;
    float damping;
    float decay;
    float level;  // 0: under the duck.
  } cases[] = {
    { 24000, 9000.0, 0.5f, 0.5f, 0.0f },
    { 24000, 9000.0, 1.0f, 0.7f, 0.0f },
    { 48000, 15000.0, 0.75f, 0.7f, 0.0f },
    { 24000, 9000.0, 0.5f, 0.7f, 0.25f },
    { 24000, 9000.0, 0.5f, 0.84f, 0.25f },
    { 48000, 15000.0, 0.75f, 0.7f, 1.0f },
    { 48000, 15000.0, 0.75f, 0.84f, 1.0f },
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    Bench& b = a_bench;
    b.Init(cases[i].rate);
    b.c.pitch = Pitch(3000.0);
    b.c.damping = cases[i].damping;
    b.c.decay = cases[i].decay;
    const float level = cases[i].level > 0.0f ? cases[i].level : 0.05f;
    uint32_t n = 0;
    float low = 1.0f;
    float high = 0.0f;
    for (int block = 0; block < 4000 * 8; ++block) {
      FloatFrame in[12];
      for (int j = 0; j < b.size; ++j, ++n) {
        const double t = double(n) / b.rate;
        const double fade = t < 1.0 ? 0.5 - 0.5 * cos(M_PI * t) : 1.0;
        in[j].l = in[j].r = float(
            level * fade * sin(2.0 * M_PI * cases[i].in * n / b.rate));
      }
      b.Block(in);
      if (block >= 4000 * 7) {
        low = std::min(low, b.r.duck(b.r.voice()));
        high = std::max(high, b.r.duck(b.r.voice()));
      }
    }
    const double alias = Db(Tail(b.out, b.rate, 3000.0));
    const double tone = Db(Tail(b.out, b.rate, cases[i].in));
    printf("alias %d Hz, %.0f in at %.2f: 3 kHz %.1f dB under the tone, duck "
        "%.3f to %.3f\n", cases[i].rate, cases[i].in, level, tone - alias,
        low, high);
    CHECK(tone - alias > 80.0);
    CHECK(b.r.clamped() == 0);
    if (cases[i].level > 0.0f) {
      CHECK(low > 0.2f && high < 0.8f);
      CHECK(high - low < 1e-6f);
    } else {
      CHECK(low == 1.0f);
    }
  }
}

// The lowest note at 24 kHz has the longest gap between peaks, where the
// detector droops most: the gain still holds still, and comes back when the
// drive goes.
void TestDuckCorner() {
  test_checker.Start("TestDuckCorner");
  Bench& b = a_bench;
  b.Init(24000);
  const double f = 24000.0 / 1497.0;
  b.c.pitch = Pitch(f);
  b.c.decay = 0.7f;
  b.Drive(20.0, f, 1.0f, false);
  float low = 1.0f;
  float high = 0.0f;
  for (size_t i = b.trace.size() - 24000; i < b.trace.size(); ++i) {
    low = std::min(low, b.trace[i].duck[b.r.voice()]);
    high = std::max(high, b.trace[i].duck[b.r.voice()]);
  }
  printf("duck corner: %.5f to %.5f over the last second\n", low, high);
  CHECK(low > 0.2f && high < 0.9f);
  CHECK(high - low < 1e-6f);
  const size_t stop = b.trace.size();
  b.Run(3.0);
  for (size_t i = stop + 1; i < b.trace.size(); ++i) {
    if (b.trace[i].duck[b.r.voice()] < b.trace[i - 1].duck[b.r.voice()]) {
      CHECK(b.trace[i].duck[b.r.voice()] >= b.trace[i - 1].duck[b.r.voice()]);
      break;
    }
  }
  printf("duck corner: %.3f three seconds after the drive stops\n",
      b.r.duck(b.r.voice()));
  CHECK(b.r.duck(b.r.voice()) >= 0.9f);
}

float Written(const std::vector<Resonestor::Trace>& trace) {
  float peak = 0.0f;
  for (size_t i = 0; i < trace.size(); ++i) {
    peak = std::max(peak, std::max(trace[i].written[0], trace[i].written[1]));
  }
  return peak;
}

bool Finite(const std::vector<FloatFrame>& x) {
  for (size_t i = 0; i < x.size(); ++i) {
    if (!std::isfinite(x[i].l) || !std::isfinite(x[i].r)) {
      return false;
    }
  }
  return true;
}

// Held at full DENSITY under full-scale input, the duck keeps every sample
// under the clamp.
void TestDrivenHold() {
  test_checker.Start("TestDrivenHold");
  for (size_t i = 0; i < 3; ++i) {
    for (int noise = 0; noise < 2; ++noise) {
      Bench& b = a_bench;
      b.Init(kRates[i]);
      b.c.decay = 1.0f;
      b.Drive(10.0, kBase, 1.0f, noise);
      printf("driven hold %d Hz, %s: written %.2f, clamped %d\n", kRates[i],
          noise ? "noise" : "sine", Written(b.trace), b.r.clamped());
      CHECK(b.r.clamped() == 0);
      CHECK(Finite(b.out));
    }
  }
}

// A held note does not fade: no high-pass in the loop.
void TestHold() {
  test_checker.Start("TestHold");
  const float pitches[] = { -36.0f, 0.0f };
  for (size_t i = 0; i < 3; ++i) {
    for (size_t p = 0; p < 2; ++p) {
      Scene s = DefaultScene();
      s.seconds = 61.0;
      s.controls.pitch = pitches[p];
      s.controls.decay = 1.0f;
      const std::vector<FloatFrame> x = Render(kRates[i], s);
      const double f = kBase * pow(2.0, pitches[p] / 12.0);
      const double fall = Db(Magnitude(x, kRates[i], 1.0, f)) -
          Db(Magnitude(x, kRates[i], 60.0, f));
      printf("hold %d Hz, pitch %+.0f: %.2f dB lower after a minute\n",
          kRates[i], pitches[p], fall);
      CHECK(fabs(fall) < 0.5);
    }
  }
}

// The loop is passive at every setting, and unity from DENSITY 0.86.
void TestFeedbackBound() {
  test_checker.Start("TestFeedbackBound");
  for (size_t i = 0; i < 3; ++i) {
    Bench& b = a_bench;
    b.Init(kRates[i]);
    float highest = 0.0f;
    bool unity = true;
    for (int pitch = -96; pitch <= 96; pitch += 6) {
      for (int chord = 0; chord <= 16; chord += 2) {
        for (int decay = 0; decay <= 50; ++decay) {
          b.c.pitch = float(pitch);
          b.c.chord = float(chord) / 16.0f;
          b.c.decay = 0.02f * decay;
          b.Block(NULL);
          for (int p = 0; p < 4; ++p) {
            const float g = b.r.feedback(p, b.r.voice());
            highest = std::max(highest, g);
            if (b.c.decay >= 0.86f && g != 1.0f) {
              unity = false;
            }
          }
          b.out.clear();
          b.trace.clear();
        }
      }
    }
    CHECK(highest <= 1.0f);
    CHECK(unity);
  }
}

// With the loop over unity, the clamp on each written sample is the bound.
void TestClamp() {
  test_checker.Start("TestClamp");
  for (size_t i = 0; i < 3; ++i) {
    Bench& b = a_bench;
    b.Init(kRates[i]);
    b.r.set_forced_feedback(0, 1.05f);
    b.r.set_forced_feedback(1, 1.05f);
    b.c.decay = 0.9f;
    b.Pluck();
    b.Drive(10.0, 0.0, 1.0f, true);
    printf("clamp %d Hz, feedback 1.05: written %.2f\n", kRates[i],
        Written(b.trace));
    CHECK(Written(b.trace) <= 8.0f);
    CHECK(b.r.clamped() > 0);
    CHECK(Finite(b.out));
  }
}

// Driven and held while every control moves, with FREEZE edges and plucks.
void TestStress() {
  test_checker.Start("TestStress");
  for (size_t i = 0; i < 3; ++i) {
    Bench& b = a_bench;
    b.Init(kRates[i]);
    b.c.spread = 1.0f;
    b.c.decay = 1.0f;
    uint32_t state = 1;
    const int blocks = 4000 * 20;
    for (int block = 0; block < blocks; ++block) {
      const double t = block / 4000.0;
      // Triangle sweeps; periods near quarters, down to four samples.
      const float u = float(fabs(fmod(t * 0.7, 2.0) - 1.0));
      const float w = float(fabs(fmod(t * 3.1, 2.0) - 1.0));
      const float periods[] = { 4.25f, 9.5f, 33.75f, 100.25f, 700.5f };
      b.c.pitch = block % 800 < 400
          ? Pitch(b.rate / periods[(block / 800) % 5]) : -48.0f + 96.0f * u;
      b.c.chord = w;
      b.c.damping = 0.25f + 0.75f * u;
      b.c.decay = 0.8f + 0.2f * w;
      FloatFrame in[12];
      for (int j = 0; j < b.size; ++j) {
        state = state * 1664525 + 1013904223;
        in[j].l = in[j].r = float(state >> 8) / 8388608.0f - 1.0f;
      }
      b.Block(in, block % 200 == 0 ? 0 : -1, block % 137 == 0 ? 3 : -1);
    }
    const double share = double(b.r.clamped()) / (8.0 * b.n);
    printf("stress %d Hz: written %.2f, clamped %d (%.4f%%)\n", kRates[i],
        Written(b.trace), b.r.clamped(), 100.0 * share);
    CHECK(Written(b.trace) <= 8.0f);
    CHECK(Finite(b.out));
    CHECK(share < 0.001);
  }
}

// A tail runs down to nothing and stays there.
void TestQuietTail() {
  test_checker.Start("TestQuietTail");
  for (size_t i = 0; i < 3; ++i) {
    Bench& b = a_bench;
    b.Init(kRates[i]);
    b.c.decay = 0.5f;
    b.Pluck();
    for (int block = 0; block < 4000 * 120; ++block) {
      b.Block(NULL);
      if (block < 4000 * 110) {
        b.out.clear();
        b.trace.clear();
      }
    }
    double peak = 0.0;
    for (size_t j = 0; j < b.out.size(); ++j) {
      peak = std::max(peak, double(fabsf(b.out[j].l)));
      peak = std::max(peak, double(fabsf(b.out[j].r)));
    }
    printf("quiet tail %d Hz: %g after two minutes\n", kRates[i], peak);
    CHECK(peak < 1e-20);
  }
}

// DC on the inputs does not build up. A step of it leaves a slow wobble in a
// held comb, which dies over some seconds.
void TestDc() {
  test_checker.Start("TestDc");
  for (size_t i = 0; i < 3; ++i) {
    Bench& b = a_bench;
    b.Init(kRates[i]);
    b.c.decay = 1.0f;
    FloatFrame in[12];
    for (int j = 0; j < 12; ++j) {
      in[j].l = in[j].r = 0.5f;
    }
    double mean[2] = { 0.0, 0.0 };
    for (int block = 0; block < 4000 * 20; ++block) {
      b.Block(in);
      // The first five seconds and the last two.
      for (int j = 0; j < b.size; ++j) {
        if (block < 4000 * 5) {
          mean[0] += b.out[j].l / (5.0 * b.rate);
        } else if (block >= 4000 * 18) {
          mean[1] += b.out[j].l / (2.0 * b.rate);
        }
      }
      b.out.clear();
      b.trace.clear();
    }
    printf("dc %d Hz: wet mean %g at first, %g after 18 s\n", kRates[i], mean[0],
        mean[1]);
    CHECK(fabs(mean[1]) < 1e-3);
    CHECK(fabs(mean[1]) < fabs(mean[0]));
  }
}

// A pluck never reaches the duck: a twin without it sounds the same.
void TestDuckIdle() {
  test_checker.Start("TestDuckIdle");
  const float pitches[] = { -24.0f, 0.0f, 24.0f };
  const float times[] = { 0.0f, 0.5f, 1.0f };
  const float decays[] = { 0.5f, 0.8f, 1.0f };
  for (size_t i = 0; i < 3; ++i) {
    double worst = 0.0;
    for (int p = 0; p < 3; ++p) {
      for (int t = 0; t < 3; ++t) {
        for (int d = 0; d < 3; ++d) {
          Bench* benches[2] = { &a_bench, &b_bench };
          double level[2];
          for (int twin = 0; twin < 2; ++twin) {
            Bench& b = *benches[twin];
            b.Init(kRates[i]);
            b.r.set_duck_off(twin);
            b.c.pitch = pitches[p];
            b.c.burst = times[t];
            b.c.decay = decays[d];
            b.Pluck();
            b.Run(1.0);
            level[twin] = Db(Rms(b.out, b.rate, 0.0, 1.0));
          }
          worst = std::max(worst, fabs(level[0] - level[1]));
        }
      }
    }
    printf("duck idle %d Hz: plucks differ by %.3f dB at most\n", kRates[i],
        worst);
    CHECK(worst < 0.1);
  }
}

// A NaN or an infinity restarts the voice it reaches, and the module plays on.
void TestNonfinite() {
  test_checker.Start("TestNonfinite");
  const float bad[] = { NAN, INFINITY, -INFINITY };
  for (size_t i = 0; i < 3; ++i) {
    for (int k = 0; k < 3; ++k) {
      Bench& b = a_bench;
      b.Init(kRates[i]);
      b.c.decay = 1.0f;
      b.Pluck();
      b.Run(0.1);
      FloatFrame in[12] = { };
      in[2].l = bad[k];
      b.Block(in);
      // Out of the scatter line, at most 6000 samples.
      b.Run(0.5);
      b.out.clear();
      b.Pluck();
      b.Run(0.1);
      CHECK(Finite(b.out));
      CHECK(Rms(b.out, b.rate, 0.0, 0.1) > 0.01);
    }
    // In one voice's loop, that voice alone restarts.
    Bench& b = a_bench;
    b.Init(kRates[i]);
    b.c.decay = 1.0f;
    b.Pluck();
    b.Run(0.1);
    b.Pluck();
    b.Run(0.1);
    const int sounding = b.r.voice();
    b.r.set_forced_feedback(sounding, INFINITY);
    b.Run(0.1);
    CHECK(Finite(b.out));
    b.r.set_forced_feedback(sounding, -1.0f);
    b.out.clear();
    b.Run(0.1);
    // The other voice still rings.
    CHECK(Rms(b.out, b.rate, 0.0, 0.1) > 0.01);
    b.Pluck();
    b.Run(0.1);
    CHECK(Finite(b.out));
  }
}

// Ringing voices with a new pitch and a block split by FREEZE: each tap goes
// in a straight line to its target by the block's end.
void TestRamps() {
  test_checker.Start("TestRamps");
  const int splits[] = { 1, 5, 11 };
  for (size_t i = 0; i < 3; ++i) {
    for (int k = 0; k < 3; ++k) {
      Bench& b = a_bench;
      b.Init(kRates[i]);
      const int split = std::min(splits[k], b.size - 1);
      b.c.harmonics = 1.0f;
      b.Pluck();
      b.Pluck();
      // FREEZE on, then off inside the block with the new pitch: the sounding
      // voice stays, and the held one does not move.
      b.Block(NULL, -1, 0);
      b.Run(0.01);
      const int v = b.r.voice();
      float from[4];
      float held[4];
      for (int p = 0; p < 4; ++p) {
        from[p] = b.r.ramp(p, v);
        held[p] = b.r.ramp(p, !v);
      }
      b.c.pitch = 7.0f;
      b.trace.clear();
      b.Block(NULL, -1, split);
      CHECK(b.r.voice() == v);
      bool straight = true;
      bool still = true;
      bool legal = true;
      for (int p = 0; p < 4; ++p) {
        const float to = b.r.tap(p);
        for (int j = 0; j < b.size; ++j) {
          const float line = from[p] + (to - from[p]) * (j + 1) / b.size;
          straight &= fabsf(b.trace[j].tap[p][v] - line) < 1e-3f;
          still &= b.trace[j].tap[p][!v] == held[p];
          legal &= b.trace[j].tap[p][v] >= 2.0f &&
              b.trace[j].harmonic[p][v] >= 2.0f &&
              b.trace[j].tap[p][v] <= float(kResonestorMaxComb - 3);
        }
        CHECK(to < from[p]);
      }
      CHECK(straight);
      CHECK(still);
      CHECK(legal);
    }
  }
}

// REVERB's stereo ramps over its block; scatter and burst colour wait for the
// next pluck.
void TestSpread() {
  test_checker.Start("TestSpread");
  for (size_t i = 0; i < 3; ++i) {
    Bench& b = a_bench;
    Bench& twin = b_bench;
    b.Init(kRates[i]);
    twin.Init(kRates[i]);
    Bench* benches[2] = { &b, &twin };
    for (int k = 0; k < 2; ++k) {
      Random::Seed(0x21);
      benches[k]->c.spread = 1.0f;
      benches[k]->c.decay = 0.95f;
      benches[k]->Pluck();
      benches[k]->Run(0.1);
    }
    b.c.spread = 0.0f;
    b.Run(0.1);
    twin.Run(0.1);
    b.c.spread = 1.0f;
    b.out.clear();
    twin.out.clear();
    b.Block(NULL);
    twin.Block(NULL);
    double difference = 0.0;
    double sides = 0.0;
    for (int j = 0; j < b.size; ++j) {
      const float m = float(j + 1) / b.size;
      const float side = twin.out[j].l - twin.out[j].r;
      sides = std::max(sides, double(fabsf(side)));
      difference = std::max(difference,
          double(fabsf(b.out[j].l - b.out[j].r - side * m)));
    }
    CHECK(sides > 1e-2);
    CHECK(difference < 1e-4);
    const float scatter = b.r.scatter();
    const float comb = b.r.burst_comb();
    b.c.spread = 0.2f;
    b.c.burst = 0.9f;
    b.Drive(0.05, 0.0, 0.5f, true);
    CHECK(b.r.scatter() == scatter);
    CHECK(b.r.burst_comb() == comb);
    b.Pluck();
    CHECK(b.r.scatter() == 0.2f);
    CHECK(b.r.burst_comb() < comb);
  }
}

// PITCH and SHAPE moving fast sound as they do computed every sample.
void TestSweep() {
  test_checker.Start("TestSweep");
  for (size_t i = 0; i < 3; ++i) {
    const int rate = kRates[i];
    const int size = rate / 4000;
    std::vector<FloatFrame> out[2];
    for (int twin = 0; twin < 2; ++twin) {
      Random::Seed(0x21);
      Resonestor r;
      r.Init(&storage[1], float(rate));
      Resonestor::Controls c = Defaults();
      c.decay = 0.7f;
      for (int n = 0; n < rate; n += twin ? 1 : size) {
        const int length = twin ? 1 : size;
        // A triangle at 20 Hz, as at the end of each block.
        const int end = twin ? n + 1 : n + size;
        const float u = float(fabs(fmod(40.0 * end / rate, 2.0) - 1.0));
        c.pitch = -1.0f + 2.0f * u;
        c.damping = 0.6f + 0.2f * u;
        FloatFrame in[12];
        FloatFrame o[12];
        for (int j = 0; j < length; ++j) {
          in[j].l = in[j].r = float(
              0.2 * sin(2.0 * M_PI * kBase * (n + j) / rate));
        }
        Block(&r, c, false, false, in, o, length);
        out[twin].insert(out[twin].end(), o, o + length);
      }
    }
    std::vector<FloatFrame> difference(out[0].size());
    for (size_t j = 0; j < difference.size(); ++j) {
      difference[j].l = out[0][j].l - out[1][j].l;
      difference[j].r = out[0][j].r - out[1][j].r;
    }
    const double under = Db(Rms(out[1], rate, 0.1, 1.0)) -
        Db(Rms(difference, rate, 0.1, 1.0));
    printf("sweep %d Hz: %.1f dB between the blocks and every sample\n", rate,
        under);
    CHECK(under > 40.0);
  }
}

// A voice held loud under FREEZE, the next pluck to land on it.
void Loud(Bench* b, int rate, float level = 1.0f) {
  b->Init(rate);
  b->c.decay = 1.0f;
  b->c.burst = 0.0f;
  b->Block(NULL, -1, 0);
  b->Drive(3.0, kBase, level, false);
  b->Run(0.1);
  b->out.clear();
  b->trace.clear();
}

float Peak(const std::vector<FloatFrame>& x, size_t from, size_t to) {
  float peak = 0.0f;
  for (size_t i = from; i < to; ++i) {
    peak = std::max(peak, std::max(fabsf(x[i].l), fabsf(x[i].r)));
  }
  return peak;
}

// The voice a pluck will land on fades out over its 2.5 ms of notice.
void TestReuseFade() {
  test_checker.Start("TestReuseFade");
  const int edges[] = { 0, 3, 5 };
  for (size_t i = 0; i < 3; ++i) {
    for (int k = 0; k < 4; ++k) {
      Bench& b = a_bench;
      Bench& twin = b_bench;
      Loud(&b, kRates[i]);
      Loud(&twin, kRates[i]);
      const int delay = 10 * b.size;
      int from;
      int pluck;
      if (k < 3) {
        // The jack.
        from = edges[k];
        pluck = from + delay - 1;
        b.DelayedPulse(from);
      } else {
        // The button: notice from the block of the press, heard ten later.
        from = 0;
        pluck = delay;
        for (int block = 0; block < 10; ++block) {
          b.Block(NULL, -1, -1, 0, b.size);
        }
        b.c.button = true;
        b.Block(NULL);
        b.c.button = false;
      }
      twin.Run(double(b.out.size()) / b.rate + 0.001);
      const float tail = Peak(twin.out, 0, pluck);
      double error = 0.0;
      for (int j = 0; j < pluck; ++j) {
        const float ramp = j < from ? 1.0f : std::max(
            1.0f - float(j - from + 1) / float(delay - 1), 0.0f);
        error = std::max(error,
            double(fabsf(b.out[j].l - twin.out[j].l * ramp)));
        error = std::max(error,
            double(fabsf(b.out[j].r - twin.out[j].r * ramp)));
      }
      CHECK(tail > 1.0f);
      CHECK(error < 1e-4 * tail);
      CHECK(Peak(b.out, pluck - 1, pluck) < 1e-3f * tail);
      // The pluck lands, and at full gain.
      CHECK(b.trace[pluck].fade[b.r.voice()] == 1.0f);
      CHECK(b.trace[pluck - 1].fade[b.r.voice()] < 0.01f);
    }
  }
}

// Plucks closer than the notice, and FREEZE moving while a pulse is on its
// way.
void TestPartialFade() {
  test_checker.Start("TestPartialFade");
  for (size_t i = 0; i < 3; ++i) {
    Bench& b = a_bench;
    Bench& twin = b_bench;
    Loud(&b, kRates[i]);
    const int delay = 10 * b.size;
    const int apart = b.rate / 1000;
    const int voice = b.r.voice();
    b.DelayedPulse(0, apart);
    const int second = apart + delay - 1;
    const float done = float(apart) / float(delay - 1);
    CHECK(b.r.voice() == voice);
    // The first pluck, and the second's fade starting with it.
    CHECK(b.trace[delay - 2].fade[voice] < 0.7f);
    CHECK(b.trace[delay - 1].fade[voice] > 0.98f);
    CHECK(fabsf(b.trace[second - 1].fade[voice] - (1.0f - done)) <
        1.5f / delay);
    CHECK(b.trace[second].fade[voice] == 1.0f);
    // With FREEZE off, the second pluck cuts off a voice that was ringing
    // loud. Against the same plucks on a silent one, only that ringing
    // differs, and it does not step the output.
    Bench* benches[2] = { &b, &twin };
    for (int silent = 0; silent < 2; ++silent) {
      Random::Seed(1);
      Loud(benches[silent], kRates[i], silent ? 0.0f : 1.0f);
      benches[silent]->Block(NULL, -1, 0);
      benches[silent]->out.clear();
      benches[silent]->DelayedPulse(0, apart);
    }
    const float tail = b.out[second - 1].l - twin.out[second - 1].l;
    const float left = b.out[second].l - twin.out[second].l - tail;
    const float right = b.out[second].r - twin.out[second].r -
        (b.out[second - 1].r - twin.out[second - 1].r);
    CHECK(fabsf(tail) > 0.05f);
    CHECK(std::max(fabsf(left), fabsf(right)) < 0.1f * fabsf(tail));

    // FREEZE released half way: the fade moves to the other voice.
    Loud(&b, kRates[i]);
    const int held = b.r.voice();
    for (int block = 0; block < 5; ++block) {
      b.Block(NULL, -1, -1, 0, b.size);
    }
    b.Block(NULL, -1, 0, 0, b.size);
    CHECK(b.r.voice() == held);
    for (int block = 6; block < 10; ++block) {
      b.Block(NULL, -1, -1, 0, b.size);
    }
    CHECK(b.r.fade(!held) < 0.7f);
    CHECK(b.r.fade(held) > 0.3f);
    b.Block(NULL, 0);
    CHECK(b.r.voice() == !held);
    CHECK(b.r.fade(!held) == 1.0f);

    // FREEZE rising with the pluck: one move, onto the voice that faded.
    b.Init(kRates[i]);
    const int sounding = b.r.voice();
    for (int block = 0; block < 10; ++block) {
      b.Block(NULL, -1, -1, 0, b.size);
    }
    CHECK(b.r.fade(!sounding) < 0.01f);
    b.Block(NULL, 0, 0);
    CHECK(b.r.voice() == !sounding);
  }
}

// A pluck moves the input to the other voice. The one it leaves closes over
// the notice instead of in one step; the new one is open at once.
void TestInputHandoff() {
  test_checker.Start("TestInputHandoff");
  for (size_t i = 0; i < 3; ++i) {
    for (int frozen = 0; frozen < 2; ++frozen) {
      Bench& b = a_bench;
      // Loud leaves FREEZE on. The duck is off, so that the gain fed to a
      // voice is the switch's alone.
      Loud(&b, kRates[i]);
      b.r.set_duck_off(true);
      b.Block(NULL, -1, frozen ? -1 : 0);
      b.trace.clear();
      const int old = b.r.voice();
      const int pluck = 10 * b.size - 1;
      // A tone stays patched in.
      for (int block = 0; block < 12; ++block) {
        FloatFrame in[12];
        for (int j = 0; j < b.size; ++j) {
          in[j].l = in[j].r =
              float(sin(2.0 * M_PI * kBase * (b.n + j) / b.rate));
        }
        b.Block(in, block == 9 ? b.size - 1 : -1, -1, block < 10 ? 0 : -1,
            block == 9 ? b.size - 1 : b.size);
      }
      float step = 0.0f;
      for (size_t n = 1; n < b.trace.size(); ++n) {
        step = std::max(step, fabsf(
            b.trace[n].excitation[old] - b.trace[n - 1].excitation[old]));
      }
      CHECK(b.trace[0].excitation[old] > 0.9f);
      CHECK(step < 2.0f / float(pluck));
      if (frozen) {
        CHECK(b.r.voice() == old);
        CHECK(b.trace[pluck - 1].excitation[old] > 0.9f);
      } else {
        CHECK(b.r.voice() == !old);
        CHECK(b.trace[pluck].excitation[old] == 0.0f);
        CHECK(b.trace[pluck].excitation[!old] > 0.99f);
      }
      if (!frozen) {
        printf("input handoff at %d Hz: largest step %f of the input\n",
            kRates[i], step);
      }
    }
    // A second pluck inside the notice takes back a voice that is still
    // closed, and it is open at once too.
    Bench& b = a_bench;
    Loud(&b, kRates[i]);
    b.r.set_duck_off(true);
    b.Block(NULL, -1, 0);
    b.trace.clear();
    const int apart = b.rate / 1000;
    const int voice = b.r.voice();
    b.DelayedPulse(0, apart);
    const int second = apart + 10 * b.size - 1;
    CHECK(b.r.voice() == voice);
    CHECK(b.trace[second - 1].excitation[!voice] < 0.7f);
    CHECK(b.trace[second].excitation[voice] > 0.99f);
  }
}

// FREEZE pressed half way through a pluck's notice moves the voices: the one
// left, partly closed, must not reopen in one step. The route crosses over the
// block, so no sample may move further than that does.
void TestInputFreeze() {
  test_checker.Start("TestInputFreeze");
  for (size_t i = 0; i < 3; ++i) {
    Bench& b = a_bench;
    Loud(&b, kRates[i]);
    b.r.set_duck_off(true);
    b.Block(NULL, -1, 0);
    b.trace.clear();
    const int old = b.r.voice();
    for (int block = 0; block < 12; ++block) {
      b.Block(NULL, block == 9 ? b.size - 1 : -1, block == 5 ? 0 : -1,
          block < 10 ? 0 : -1, block == 9 ? b.size - 1 : b.size);
    }
    float step = 0.0f;
    for (size_t n = 1; n < b.trace.size(); ++n) {
      for (int v = 0; v < 2; ++v) {
        step = std::max(step, fabsf(
            b.trace[n].excitation[v] - b.trace[n - 1].excitation[v]));
      }
    }
    CHECK(b.r.voice() == !old);
    CHECK(b.trace[5 * b.size - 1].excitation[old] < 0.6f);
    CHECK(step < 1.5f / float(b.size));
    printf("input under FREEZE at %d Hz: largest step %f\n", kRates[i], step);
  }
}

// Only the voice that plays is fed, from the first sample.
void TestFirstBlock() {
  test_checker.Start("TestFirstBlock");
  for (size_t i = 0; i < 3; ++i) {
    Bench& b = a_bench;
    b.Init(kRates[i]);
    b.Block(NULL);
    for (int n = 0; n < b.size; ++n) {
      CHECK(b.trace[n].excitation[b.r.voice()] == 1.0f);
      CHECK(b.trace[n].excitation[!b.r.voice()] == 0.0f);
    }
  }
}

// A reused voice keeps nothing of its last note.
void TestReuse() {
  test_checker.Start("TestReuse");
  for (size_t i = 0; i < 3; ++i) {
    Bench* benches[2] = { &a_bench, &b_bench };
    double level[2];
    for (int twin = 0; twin < 2; ++twin) {
      Bench& b = *benches[twin];
      b.Init(kRates[i]);
      b.c.decay = 1.0f;
      b.Drive(3.0, kBase, twin ? 0.0f : 1.0f, false);
      b.Pluck();
      b.Run(0.5);
      b.c.pitch = 5.0f;
      b.out.clear();
      b.Pluck();
      b.Run(1.0);
      level[twin] = Db(Rms(b.out, b.rate, 0.5, 1.0));
    }
    printf("reuse %d Hz: %.1f dB, never loud %.1f dB\n", kRates[i], level[0],
        level[1]);
    CHECK(fabs(level[0] - level[1]) < 1.0);
  }
}

// FREEZE on and the pitch moving while a pulse waits: from the pluck's first
// sample the taps and the burst are the new note's.
void TestHeldPluck() {
  test_checker.Start("TestHeldPluck");
  const int edges[] = { 0, 5, 11 };
  for (size_t i = 0; i < 3; ++i) {
    for (int k = 0; k < 3; ++k) {
      Bench& b = a_bench;
      b.Init(kRates[i]);
      const int edge = std::min(edges[k], b.size - 1);
      b.c.decay = 0.9f;
      b.Block(NULL, -1, 0);
      b.Pluck();
      b.Run(0.01);
      const int voice = b.r.voice();
      const float old = b.r.ramp(0, voice);
      b.c.pitch = 7.0f;
      b.c.hold_tuning = true;
      b.trace.clear();
      b.Block(NULL, edge);
      CHECK(b.r.voice() == voice);
      CHECK(b.r.tap(0) < old);
      for (int p = 0; p < 4; ++p) {
        CHECK(b.trace[edge].tap[p][voice] == b.r.tap(p));
        CHECK(b.trace[edge].harmonic[p][voice] == b.r.harmonic_tap(p));
        if (edge > 0) {
          CHECK(b.trace[edge - 1].tap[p][voice] > b.r.tap(p));
        }
      }
      // TIME noon: the burst lasts one period of the new note.
      const float period = b.rate / kBase / powf(2.0f, 7.0f / 12.0f);
      CHECK(fabsf(b.r.burst_time() - (period - (b.size - edge))) < 0.5f);
    }
    // Two edges in one block, both under the new tuning.
    Bench& b = a_bench;
    b.Init(kRates[i]);
    b.Block(NULL, -1, 0);
    b.c.pitch = 7.0f;
    b.c.hold_tuning = true;
    bool trigger[12] = { };
    bool freeze[12];
    const bool notice[12] = { };
    std::fill(&freeze[0], &freeze[12], true);
    trigger[1] = trigger[4] = true;
    FloatFrame in[12] = { };
    FloatFrame out[12];
    const int before = b.r.configurations();
    b.r.Process(b.c, trigger, notice, freeze, in, out, b.size);
    CHECK(b.r.configurations() - before == 2);
    CHECK(b.r.tap(0) < 0.8f * b.rate / kBase);
  }
}

// The same with the tuning held and moving: at most two setups a voice.
void TestHeldEdgeCost() {
  test_checker.Start("TestHeldEdgeCost");
  Resonestor r;
  r.Init(&storage[1], 48000.0f);
  Resonestor::Controls c = Defaults();
  FloatFrame in[12] = { };
  FloatFrame out[12];
  bool trigger[12];
  bool freeze[12];
  const bool notice[12] = { };
  int most = 0;
  for (int block = 0; block < 64; ++block) {
    for (int i = 0; i < 12; ++i) {
      trigger[i] = i & 1;
      freeze[i] = (i + block) & 2;
    }
    c.hold_tuning = block & 1;
    c.pitch = float(block % 24);
    const int before = r.configurations();
    r.Process(c, trigger, notice, freeze, in, out, 12);
    most = std::max(most, r.configurations() - before);
    // Then with every pluck drawing a new note and chord.
    if (block == 31) {
      for (int i = 0; i < Resonestor::RANDOM_LAST; ++i) {
        c.random[i].base = 0.5f;
        c.random[i].attenuverter = -1.0f;
      }
    }
  }
  printf("held edges: %d setups a block at most\n", most);
  // Six plucks in 12 samples, each with its own draw, on top of the four.
  CHECK(most <= 10);
}

// Two plucks of one voice in one block: each draws its own settings.
void TestDrawEveryPluck() {
  test_checker.Start("TestDrawEveryPluck");
  Resonestor r;
  Random::Seed(1);
  r.Init(&storage[1], 48000.0f);
  // Before any pluck the burst comb's four-point read is inside its line.
  CHECK(r.burst_comb() * 300.0f + 3.0f <= 300.0f);
  Resonestor::Controls c = Defaults();
  c.random[Resonestor::RANDOM_PITCH].base = 0.0f;
  c.random[Resonestor::RANDOM_PITCH].attenuverter = -1.0f;
  FloatFrame in[12] = { };
  FloatFrame out[12];
  bool trigger[12] = { };
  bool freeze[12];
  const bool notice[12] = { };
  std::fill(&freeze[0], &freeze[12], true);
  r.Process(c, trigger, notice, freeze, in, out, 12);
  Resonestor::Trace trace[12];
  r.set_trace(trace);
  trigger[1] = trigger[4] = true;
  r.Process(c, trigger, notice, freeze, in, out, 12);
  r.set_trace(NULL);
  const int v = r.voice();
  CHECK(fabsf(trace[1].tap[0][v] - trace[4].tap[0][v]) > 1.0f);
  // SHAPE's draw alone sets the filters at each pluck: once for the block,
  // and again for both plucks.
  c.random[Resonestor::RANDOM_PITCH].attenuverter = 0.0f;
  c.random[Resonestor::RANDOM_DAMPING].base = 0.3f;
  c.random[Resonestor::RANDOM_DAMPING].attenuverter = -1.0f;
  c.damping = 0.3f;
  trigger[1] = trigger[4] = false;
  r.Process(c, trigger, notice, freeze, in, out, 12);
  const int before = r.configurations();
  trigger[1] = trigger[4] = true;
  r.Process(c, trigger, notice, freeze, in, out, 12);
  CHECK(r.configurations() - before == 3);
}

// From Init and after every block, every tap and ramp stays in its line.
void TestRampTaps() {
  test_checker.Start("TestRampTaps");
  for (size_t i = 0; i < 3; ++i) {
    Bench& b = a_bench;
    b.Init(kRates[i]);
    bool legal = true;
    float low = 1e9f;
    float high = 0.0f;
    for (int block = -1; block < 200; ++block) {
      if (block >= 0) {
        b.c.pitch = float((block * 37) % 193 - 96);
        b.c.chord = (block % 17) / 16.0f;
        b.c.harmonics = 1.0f;
        b.Block(NULL, block % 7 ? -1 : 3, block % 5 ? -1 : 2);
      }
      for (int v = 0; v < 2; ++v) {
        for (int p = 0; p < 4; ++p) {
          low = std::min(low, std::min(b.r.ramp(p, v), b.r.harmonic_ramp(p, v)));
          high = std::max(high,
              std::max(b.r.ramp(p, v), b.r.harmonic_ramp(p, v)));
          legal &= b.r.ramp(p, v) >= 2.0f &&
              b.r.harmonic_ramp(p, v) >= 2.0f &&
              b.r.ramp(p, v) <= float(kResonestorMaxComb - 3) &&
              b.r.harmonic_ramp(p, v) <= float(kResonestorMaxComb - 3);
        }
      }
    }
    CHECK(legal);
    printf("ramps %d Hz: %.4f to %.4f samples\n", kRates[i], low, high);
  }
}

// An attenurandomizer's draw on top of the knob at `base`.
void Randomize(Bench* b, int which, float base, float attenuverter) {
  RandomizedParameter* p = &b->c.random[which];
  p->base = base;
  p->attenuverter = attenuverter;
  p->has_cv = false;
  p->cv = 0.0f;
}

float Measure(const Resonestor& r, int which) {
  switch (which) {
    case Resonestor::RANDOM_CHORD:
      return r.tap(3) / r.tap(0);
    case Resonestor::RANDOM_BURST:
      return r.burst_comb();
    default:
      return r.tap(0);
  }
}

// Each attenurandomizer draws once at a pluck, for the voice it starts.
void TestRandom() {
  test_checker.Start("TestRandom");
  const float base[Resonestor::RANDOM_LAST] = { 0.0f, 0.5f, 0.3f, 0.5f };
  for (int which = 0; which < Resonestor::RANDOM_LAST; ++which) {
    Bench& b = a_bench;
    b.Init(48000);
    b.c.pitch = 0.0f;
    b.c.chord = base[Resonestor::RANDOM_CHORD];
    b.c.damping = base[Resonestor::RANDOM_DAMPING];
    b.c.burst = base[Resonestor::RANDOM_BURST];
    Randomize(&b, which, base[which], -1.0f);
    std::vector<float> drawn;
    bool held = true;
    for (int i = 0; i < 16; ++i) {
      b.Pluck();
      const float value = Measure(b.r, which);
      for (int block = 0; block < 20; ++block) {
        b.Block(NULL);
        held &= Measure(b.r, which) == value;
      }
      drawn.push_back(value);
    }
    CHECK(held);
    std::sort(drawn.begin(), drawn.end());
    CHECK(std::unique(drawn.begin(), drawn.end()) - drawn.begin() >= 4);

    // FREEZE moves to the other voice and its own draw, without a new one.
    b.Pluck();
    const float first = Measure(b.r, which);
    b.Pluck();
    const float second = Measure(b.r, which);
    b.Block(NULL, -1, 0);
    CHECK(which == Resonestor::RANDOM_BURST || Measure(b.r, which) == first);
    b.Block(NULL, -1, 0);
    b.Block(NULL, -1, 0);
    CHECK(which == Resonestor::RANDOM_BURST || Measure(b.r, which) == second);
  }

  // With CV patched and the attenurandomizer clockwise there is no draw: the
  // output is that of a resonator that was never told about randomness.
  for (int twin = 0; twin < 2; ++twin) {
    Bench& b = twin ? b_bench : a_bench;
    b.Init(48000);
    if (!twin) {
      for (int which = 0; which < Resonestor::RANDOM_LAST; ++which) {
        Randomize(&b, which, 0.0f, 1.0f);
        b.c.random[which].has_cv = true;
        b.c.random[which].cv = 0.5f;
      }
    }
    b.Pluck();
    b.Run(0.05);
    b.Pluck();
    b.Run(0.05);
  }
  CHECK(!memcmp(&a_bench.out[0], &b_bench.out[0],
      a_bench.out.size() * sizeof(FloatFrame)));

  // A knob raised after the draw stays at its end.
  float top;
  {
    Bench& twin = b_bench;
    twin.Init(48000);
    twin.c.chord = 1.0f;
    twin.Pluck();
    top = Measure(twin.r, Resonestor::RANDOM_CHORD);
    twin.Init(48000);
    twin.c.chord = 0.5f;
    twin.Pluck();
    CHECK(fabsf(Measure(twin.r, Resonestor::RANDOM_CHORD) - top) > 1e-2f);
  }
  int at_top = 0;
  for (int i = 0; i < 32; ++i) {
    Bench& b = a_bench;
    b.Init(48000);
    Random::Seed(i + 1);
    Randomize(&b, Resonestor::RANDOM_CHORD, 0.0f, 1.0f);
    b.Pluck();
    b.c.chord = 1.0f;
    b.Block(NULL);
    at_top += fabsf(Measure(b.r, Resonestor::RANDOM_CHORD) - top) < 1e-3f;
  }
  CHECK(at_top == 32);

  // Every attenurandomizer at once, with every knob raised: the chord table has
  // no entry past its end.
  Bench& b = a_bench;
  b.Init(48000);
  for (int i = 0; i < 64; ++i) {
    b.c.chord = b.c.damping = b.c.burst = 0.0f;
    for (int which = 0; which < Resonestor::RANDOM_LAST; ++which) {
      Randomize(&b, which, 0.0f, 1.0f);
    }
    b.Pluck();
    b.c.chord = b.c.damping = b.c.burst = 1.0f;
    b.Block(NULL);
    for (int p = 0; p < 4; ++p) {
      CHECK(b.r.tap(p) >= 2.0f && b.r.tap(p) <= float(kResonestorMaxComb - 3));
    }
  }
}

int main(void) {
  TestShortBurst();
  TestRandom();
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
  TestDecayRate();
  TestRampTaps();
  TestHeldPluck();
  TestHeldEdgeCost();
  TestDrawEveryPluck();
  TestRamps();
  TestSpread();
  TestSweep();
  TestReuseFade();
  TestPartialFade();
  TestInputHandoff();
  TestInputFreeze();
  TestFirstBlock();
  TestReuse();
  TestAlias();
  TestDuckCorner();
  TestDrivenHold();
  TestHold();
  TestFeedbackBound();
  TestClamp();
  TestStress();
  TestQuietTail();
  TestDc();
  TestDuckIdle();
  TestNonfinite();
  if (test_checker.failures()) {
    printf("%d failures.\n", test_checker.failures());
    return 1;
  }
  printf("All resonestor tests passed.\n");
  return 0;
}
