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
// Check Rings setup, RAM, control mapping, damping, strum precedence
// and the pitch bound.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "stmlib/dsp/dsp.h"
#include "stmlib/utils/random.h"

#include "beads/blob/plaits_blob.h"
#include "beads/blob/synth_choice.h"
#define private public
#include "beads/dsp/rings_synth.h"
#undef private
#include "beads/test/rings_core_host.h"
#include "beads/test/goertzel.h"
#include "beads/test/test_checker.h"

using namespace beads;
using namespace rings;
using namespace std;

const size_t kBlocks = 400;
const uint8_t kPoison = 0xa5;

// The core in its own RAM, as the blob's init places it.
struct Ram {
  Ram(uint8_t fill) {
    bytes = static_cast<uint8_t*>(malloc(CoreSize()));
    memset(bytes, fill, CoreSize());
  }
  ~Ram() { free(bytes); }
  void* Build() {
    return HostInit(bytes, CoreSize(), NULL);
  }
  uint8_t* bytes;
};

void Controls(size_t block, RingsSynthControls* c) {
  c->patch.structure = 0.4f;
  c->patch.brightness = 0.7f;
  c->patch.damping = 0.8f;
  c->patch.position = 0.3f;
  PerformanceState* s = &c->performance_state;
  s->internal_exciter = true;
  s->internal_note = true;
  s->internal_strum = false;
  s->strum = block % 100 == 0;
  s->tonic = kRingsRootNote;
  const float notes[4] = { 0.0f, 7.0f, 12.0f, 5.0f };
  s->note = notes[(block / 100) % 4];
  s->fm = 0.0f;
  s->chord = 3;
}

// Renders a target; returns a checksum of every output word.
uint64_t Render(void* core, const RingsSynthTarget& target) {
  stmlib::Random::Seed(1);
  RingsSynthControls c;
  Controls(0, &c);
  HostConfigure(core, &target, &c, true);
  uint64_t sum = 0;
  for (size_t b = 0; b < kBlocks; ++b) {
    float out[kRingsBlockSize];
    float aux[kRingsBlockSize];
    Controls(b, &c);
    HostRender(core, &c, out, aux, kRingsBlockSize);
    for (size_t i = 0; i < kRingsBlockSize; ++i) {
      uint32_t o, a;
      memcpy(&o, &out[i], 4);
      memcpy(&a, &aux[i], 4);
      sum = sum * 1000003u + o;
      sum = sum * 1000003u + a;
    }
  }
  return sum;
}

RingsSynthTarget Target(int core, int model, int polyphony, int fx) {
  RingsSynthTarget t;
  t.core = core;
  t.model = model;
  t.polyphony = polyphony;
  t.fx = fx;
  return t;
}

void TestSizes() {
  test_checker.Start("TestSizes");
  CHECK(CoreBlockSize() == kRingsBlockSize);
  CHECK(CoreSize() <= 256 * 1024);
  CHECK(CoreSizesAddUp());
}

void TestZeroedRam() {
  test_checker.Start("TestZeroedRam");
  const RingsSynthTarget targets[] = {
    Target(RINGS_CORE_PART, 0, 1, kRingsDefaultFx),
    Target(RINGS_CORE_PART, 2, 4, kRingsDefaultFx),
    Target(RINGS_CORE_PART, 3, 2, kRingsDefaultFx),
    Target(RINGS_CORE_STRING_SYNTH, 0, 2, 2),
  };
  for (size_t i = 0; i < sizeof(targets) / sizeof(targets[0]); ++i) {
    Ram fresh(0);
    // A bank another synth used, zeroed as the loader does before init.
    Ram used(kPoison);
    memset(used.bytes, 0, CoreSize());
    const uint64_t expected = Render(fresh.Build(), targets[i]);
    // Without it, members Rings never sets (a string synth envelope's shape)
    // would keep the old bytes: the sanitizers stop on the first read.
    CHECK(Render(used.Build(), targets[i]) == expected);
  }
}

void TestConfigure() {
  test_checker.Start("TestConfigure");
  Ram ram(0);
  void* core = ram.Build();
  RingsSynthControls c;
  Controls(0, &c);
  const RingsSynthTarget good = Target(RINGS_CORE_STRING_SYNTH, 3, 2, 5);
  CHECK(HostConfigure(core, &good, &c, true));
  // Those Rings could not render come last: a fault there stops the test.
  const RingsSynthTarget bad[] = {
    Target(RINGS_CORE_LAST, 0, 1, 0),
    Target(RINGS_CORE_PART, 0, 3, 0),
    Target(RINGS_CORE_PART, 0, 8, 0),
    Target(RINGS_CORE_PART, 0, 1, kNumRingsFx),
    Target(RINGS_CORE_PART, kNumRingsModels, 1, 0),
    Target(RINGS_CORE_PART, 0, 0, 0),
  };
  for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
    CHECK(!CoreValid(bad[i]));
    CHECK(!HostConfigure(core, &bad[i], &c, false));
    CHECK(!memcmp(&CoreTarget(core), &good, sizeof(good)));
  }
  for (int p = 1; p <= 4; p *= 2) {
    CHECK(CoreValid(Target(RINGS_CORE_PART, 5, p, 5)));
  }
}

void TestControlMapping() {
  test_checker.Start("TestControlMapping");
  RingsSynth synth;
  synth.Init();
  RingsSynthControls c;
  synth.ComputeControls(
      0.0f, 1.0f, 1.2f, -0.1f, 0.5f, false, false, false, &c);
  CHECK(c.patch.structure == kRingsMaxStructure);
  CHECK(c.patch.brightness == 1.0f);
  CHECK(c.patch.position == 0.0f);
  CHECK(c.patch.damping == 0.5f);
  CHECK(c.performance_state.tonic == kRingsRootNote);
  CHECK(c.performance_state.fm == 0.0f);
  CHECK(c.performance_state.internal_exciter);
  CHECK(c.performance_state.chord == kNumChords - 1);
  // FREEZE holds the longest decay the resonator's Q table reaches (#468).
  synth.ComputeControls(
      0.0f, 0.5f, 0.5f, 0.5f, 0.2f, true, false, false, &c);
  CHECK(c.patch.damping == kRingsMaxDamping);
  synth.ComputeControls(
      0.0f, 0.5f, 0.5f, 0.5f, 1.2f, false, false, false, &c);
  CHECK(c.patch.damping == kRingsMaxDamping);
  // The pitch stays inside Rings' own reach.
  synth.ComputeControls(
      200.0f, 0.5f, 0.5f, 0.5f, 0.2f, false, false, false, &c);
  CHECK(c.performance_state.tonic + c.performance_state.note ==
      kRingsHighestNote);
  synth.ComputeControls(
      -200.0f, 0.5f, 0.5f, 0.5f, 0.2f, false, false, false, &c);
  CHECK(c.performance_state.tonic + c.performance_state.note ==
      kRingsLowestNote);
  synth.ComputeControls(
      7.0f, 0.5f, 0.5f, 0.5f, 0.2f, false, false, false, &c);
  CHECK(c.performance_state.note == 7.0f);

  // Chords: Rings' 0.1 hysteresis between the eleven steps.
  synth.ComputeControls(
      0.0f, 0.0f, 0.5f, 0.5f, 0.5f, false, false, false, &c);
  CHECK(c.performance_state.chord == 0);
  synth.ComputeControls(
      0.0f, 0.059f, 0.5f, 0.5f, 0.5f, false, false, false, &c);
  CHECK(c.performance_state.chord == 0);
  synth.ComputeControls(
      0.0f, 0.061f, 0.5f, 0.5f, 0.5f, false, false, false, &c);
  CHECK(c.performance_state.chord == 1);
  synth.ComputeControls(
      0.0f, 0.041f, 0.5f, 0.5f, 0.5f, false, false, false, &c);
  CHECK(c.performance_state.chord == 1);
  synth.ComputeControls(
      0.0f, 0.039f, 0.5f, 0.5f, 0.5f, false, false, false, &c);
  CHECK(c.performance_state.chord == 0);

  // FEEDBACK: twelve zones, models then FX; the idle core keeps its own.
  RingsSynthTarget t;
  synth.ComputeTarget(0.0f, 1, &t);
  CHECK(t.core == RINGS_CORE_PART && t.model == 0 && t.fx == kRingsDefaultFx);
  synth.ComputeTarget(2.5f / 12.0f, 2, &t);
  CHECK(t.core == RINGS_CORE_PART && t.model == 2 && t.polyphony == 2);
  synth.ComputeTarget(1.0f, 4, &t);
  CHECK(t.core == RINGS_CORE_STRING_SYNTH && t.model == 2 && t.fx == 5);
  CHECK(t.polyphony == 4);
  synth.ComputeTarget(6.5f / 12.0f, 3, &t);
  CHECK(t.core == RINGS_CORE_STRING_SYNTH && t.fx == 0 && t.polyphony == 1);
  synth.ComputeTarget(5.5f / 12.0f, 1, &t);
  CHECK(t.core == RINGS_CORE_PART && t.model == 5 && t.fx == 0);
  CHECK(CoreValid(t));
  // Hysteresis at a zone edge.
  synth.ComputeTarget(6.0f / 12.0f + 0.003f, 1, &t);
  CHECK(t.core == RINGS_CORE_PART && t.model == 5);
  synth.ComputeTarget(6.0f / 12.0f + 0.005f, 1, &t);
  CHECK(t.core == RINGS_CORE_STRING_SYNTH);
  int previous = -1;
  for (int i = 0; i <= 1000; ++i) {
    synth.ComputeTarget(float(i) / 1000.0f, 1, &t);
    const int zone = t.core == RINGS_CORE_PART ? t.model : 6 + t.fx;
    CHECK(zone >= previous);
    CHECK(CoreValid(t));
    previous = zone;
  }
  CHECK(previous == kNumRingsZones - 1);
}

// FREEZE and DRY/WET fully clockwise render every zone at full damping: the
// sanitizers stop on a read past a table's end (#468).
void TestFullDamping() {
  test_checker.Start("TestFullDamping");
  RingsSynth synth;
  synth.Init();
  for (int sustain = 0; sustain < 2; ++sustain) {
    for (int zone = 0; zone < kNumRingsZones; ++zone) {
      const RingsSynthTarget t = zone < kNumRingsModels
          ? Target(RINGS_CORE_PART, zone, 1, kRingsDefaultFx)
          : Target(RINGS_CORE_STRING_SYNTH, 0, 1, zone - kNumRingsModels);
      Ram ram(0);
      void* core = ram.Build();
      RingsSynthControls c;
      synth.ComputeControls(0.0f, 0.4f, 0.5f, 0.5f, 1.0f, sustain, false,
                            false, &c);
      CHECK(c.patch.damping < 1.0f);
      CHECK(HostConfigure(core, &t, &c, true));
      float peak = 0.0f;
      for (int b = 0; b < 200; ++b) {
        c.performance_state.internal_strum = false;
        c.performance_state.strum = b % 100 == 1;
        float out[kRingsBlockSize];
        float aux[kRingsBlockSize];
        HostRender(core, &c, out, aux, kRingsBlockSize);
        for (size_t i = 0; i < kRingsBlockSize; ++i) {
          peak = max(peak, fabsf(out[i]) + fabsf(aux[i]));
        }
      }
      CHECK(peak > 0.001f);
    }
  }
}

// The active chord tables' range of offsets, read from Rings' source.
void ChordOffsets(const char* path, float* lowest, float* highest) {
  ifstream file(path);
  stringstream text;
  text << file.rdbuf();
  const string s = text.str();
  const size_t begin = s.find("#ifdef BRYAN_CHORDS");
  const size_t end = s.find("#else", begin);
  CHECK(begin != string::npos && end != string::npos);
  string table = s.substr(begin, end - begin);
  table = table.substr(table.find('{'));
  *lowest = 1000.0f;
  *highest = -1000.0f;
  int count = 0;
  for (size_t i = 0; i < table.size(); ++i) {
    if (table.compare(i, 2, "//") == 0) {
      i = table.find('\n', i);
      continue;
    }
    if (isdigit(table[i]) || table[i] == '-') {
      char* stop;
      const float value = strtof(&table[i], &stop);
      *lowest = min(*lowest, value);
      *highest = max(*highest, value);
      i = stop - table.c_str() - 1;
      ++count;
    }
  }
  CHECK(count > 100);
}

// SemitonesToRatio's index stays in its 257-entry table.
bool InTable(float semitones) {
  const float pitch = semitones + 128.0f;
  return pitch >= 0.0f && pitch < 257.0f;
}

void TestPitchBound() {
  test_checker.Start("TestPitchBound");
  ifstream dsp("rings/dsp/dsp.h");
  stringstream text;
  text << dsp.rdbuf();
  CHECK(text.str().find("\n#define BRYAN_CHORDS\n") != string::npos);
  float part_low, part_high, synth_low, synth_high;
  ChordOffsets("rings/dsp/part.cc", &part_low, &part_high);
  ChordOffsets("rings/dsp/string_synth_part.cc", &synth_low, &synth_high);
  printf("chord offsets: Part %+.2f to %+.2f, Disastrous peace %+.2f to "
         "%+.2f\n", part_low, part_high, synth_low, synth_high);
  // Sympathetic strings: notes - 12 to + 24, detuned by up to 0.017.
  const float lowest = min(min(part_low, synth_low), -12.0f);
  const float highest = max(max(part_high, synth_high), 24.0f + 0.017f);
  // Every note Rings computes is tonic + note + offset - 69 (fm is 0); the
  // note filter only interpolates between notes it was given.
  CHECK(InTable(kRingsLowestNote + lowest - 69.0f));
  CHECK(InTable(kRingsHighestNote + highest - 69.0f));
  CHECK(InTable(kRingsRootNote - 69.0f));
  // A negative control: Beads' pitch without the clamp could leave it.
  CHECK(!InTable(kRingsRootNote + 160.0f + highest - 69.0f));

  // Every model and FX at both extremes, under the sanitizers.
  for (int extreme = 0; extreme < 2; ++extreme) {
    for (int zone = 0; zone < kNumRingsZones; ++zone) {
      for (int p = 1; p <= 4; p *= 2) {
        Ram ram(0);
        void* core = ram.Build();
        RingsSynth synth;
        synth.Init();
        RingsSynthTarget t;
        synth.ComputeTarget((float(zone) + 0.5f) / kNumRingsZones, p, &t);
        RingsSynthControls c;
        const float pitch = extreme ? 500.0f : -500.0f;
        synth.ComputeControls(pitch, 0.9f, 1.0f, 0.5f, 0.5f, false, true,
                              true, &c);
        HostConfigure(core, &t, &c, true);
        for (int b = 0; b < 50; ++b) {
          float out[kRingsBlockSize];
          float aux[kRingsBlockSize];
          synth.ComputeControls(pitch, float(b % 11) / 10.0f, 1.0f, 0.5f,
                                0.5f, false, b % 10 == 0, true, &c);
          HostRender(core, &c, out, aux, kRingsBlockSize);
          for (size_t i = 0; i < kRingsBlockSize; ++i) {
            CHECK(std::isfinite(out[i]) && std::isfinite(aux[i]));
          }
        }
      }
    }
  }
}

// A synth header as the region gives it.
PlaitsBlobSynthHeader SynthHeader() {
  PlaitsBlobSynthHeader h;
  memset(&h, 0, sizeof(h));
  h.kind = kPlaitsBlobKindSynth;
  h.id = kRingsSynthId;
  h.ram_size = CoreSize();
  h.controls_size = sizeof(RingsSynthControls);
  h.block_size = kRingsBlockSize;
  return h;
}

inline const uint8_t* Bytes(const PlaitsBlobSynthHeader& h) {
  return reinterpret_cast<const uint8_t*>(&h);
}

// The note the core last received.
static float rendered_note;

void NoteRender(void* context, RingsSynthControls* controls, float* out,
                float* aux, size_t size) {
  rendered_note = controls->performance_state.note;
  HostRender(context, controls, out, aux, size);
}

// The note holds across a midpoint until 1/16 of a step past it; a scale
// turned off and on again forgets it (#441).
void TestRingsPitchHysteresis() {
  test_checker.Start("TestRingsPitchHysteresis");
  static uint16_t reverb_buffer[32768];
  Ram ram(kPoison);
  RingsSynth synth;
  synth.Init(reverb_buffer);
  synth.set_entries(&HostInit, &HostConfigure, &NoteRender);
  synth.InitVoices(ram.bytes, CoreSize(), NULL, 0.0f);
  synth.set_pitch_scale(PITCH_SCALE_CHROMATIC);
  Parameters p;
  memset(&p, 0, sizeof(p));
  p.time.base = p.size.base = p.shape.base = 0.5f;
  ModulatedParameter density;
  memset(&density, 0, sizeof(density));
  density.base = 0.5f;
  Processor::MixParameters mix;
  memset(&mix, 0, sizeof(mix));
  bool freeze[kRingsBlockSize];
  std::fill(&freeze[0], &freeze[kRingsBlockSize], false);
  FloatFrame out[kRingsBlockSize];
  // Chromatic, then Off and on again at the same pitch: a fresh note.
  const float pitches[5] = { 0.49f, 0.54f, 0.54f, 0.54f, 0.43f };
  const float notes[5] = { 0.0f, 0.0f, 0.54f, 1.0f, 0.0f };
  float root = 0.0f;
  for (int i = 0; i < 5; ++i) {
    if (i == 2 || i == 3) {
      ForgetQuantizedNotes();  // As SysTick does when it publishes a scale.
    }
    synth.set_pitch_scale(i == 2 ? PITCH_SCALE_OFF : PITCH_SCALE_CHROMATIC);
    p.pitch.base = pitches[i];
    synth.Render(SEED_BUTTON_STATE_OFF, NULL, freeze,
        Synth::RESOLUTION_16_BIT, density, p, mix, out, kRingsBlockSize);
    if (i == 0) {
      root = rendered_note;
    }
    CHECK(fabsf(rendered_note - root - notes[i]) < 1e-4f);
  }
}

// The notes and strum of one rendered block; the strummer's choice.
static bool rendered_strum;

void StrumRender(void* context, RingsSynthControls* controls, float* out,
                 float* aux, size_t size) {
  NoteRender(context, controls, out, aux, size);
  rendered_strum = controls->performance_state.strum;
}

// PITCH's attenurandomizer draws one offset per strum, as for a Plaits note;
// PITCH CV stays 1V/O and Pitch scale snaps the sum.
void TestRingsRandomPitch() {
  test_checker.Start("TestRingsRandomPitch");
  static uint16_t reverb_buffer[32768];
  Processor::MixParameters mix;
  memset(&mix, 0, sizeof(mix));
  ModulatedParameter density;
  memset(&density, 0, sizeof(density));
  density.base = 0.5f;
  bool freeze[kRingsBlockSize];
  std::fill(&freeze[0], &freeze[kRingsBlockSize], false);
  stmlib::GateFlags low[kRingsBlockSize];
  stmlib::GateFlags edge[kRingsBlockSize];
  std::fill(&low[0], &low[kRingsBlockSize], stmlib::GATE_FLAG_LOW);
  std::fill(&edge[0], &edge[kRingsBlockSize], stmlib::GATE_FLAG_HIGH);
  edge[0] = stmlib::GATE_FLAG_HIGH | stmlib::GATE_FLAG_RISING;
  FloatFrame out[kRingsBlockSize];

  // Knob at noon, clockwise and counter-clockwise; unpatched and patched.
  const float amounts[3] = { 0.0f, 1.0f, -1.0f };
  for (int a = 0; a < 3; ++a) {
    for (int patched = 0; patched < 2; ++patched) {
      for (int scale = 0; scale < 2; ++scale) {
        Ram ram(0);
        RingsSynth synth;
        synth.Init(reverb_buffer);
        synth.set_entries(&HostInit, &HostConfigure, &StrumRender);
        synth.InitVoices(ram.bytes, CoreSize(), NULL, 0.0f);
        synth.set_pitch_scale(scale ? PITCH_SCALE_CHROMATIC : PITCH_SCALE_OFF);
        Parameters p;
        memset(&p, 0, sizeof(p));
        p.time.base = p.size.base = p.shape.base = 0.5f;
        p.pitch.base = 3.0f;
        p.pitch.attenuverter = amounts[a];
        p.pitch.has_cv = patched;
        p.pitch.cv = patched ? 4.0f : 0.0f;
        const float root = patched ? 7.0f : 3.0f;
        float held = root;
        int changed = 0;
        stmlib::Random::Seed(1);
        for (int strum = 0; strum < 8; ++strum) {
          for (int b = 0; b < 60; ++b) {
            synth.Render(SEED_BUTTON_STATE_OFF, b ? low : edge, freeze,
                Synth::RESOLUTION_16_BIT, density, p, mix, out,
                kRingsBlockSize);
            CHECK(rendered_strum == !b);
            if (!b) {
              changed += fabsf(rendered_note - held) > 0.01f;
              held = rendered_note;
            } else {
              CHECK(rendered_note == held);
            }
          }
          CHECK(!scale || held == floorf(held));
        }
        CHECK(a ? changed >= 6 : changed == 0 && held == root);
      }
    }
  }

  // SEED unpatched: a drawn offset is not a PITCH step, so nothing strums
  // itself, and a real step strums once.
  Ram ram(0);
  RingsSynth synth;
  synth.Init(reverb_buffer);
  synth.set_entries(&HostInit, &HostConfigure, &StrumRender);
  synth.InitVoices(ram.bytes, CoreSize(), NULL, 0.0f);
  Parameters p;
  memset(&p, 0, sizeof(p));
  p.time.base = p.size.base = p.shape.base = 0.5f;
  p.pitch.attenuverter = 1.0f;
  p.pitch.has_cv = true;
  stmlib::Random::Seed(1);
  int strums = 0;
  float before = 0.0f;
  for (int b = 0; b < 800; ++b) {
    p.pitch.cv = b < 100 ? 0.0f : (b < 450 ? 5.0f : 12.0f);
    synth.Render(SEED_BUTTON_STATE_OFF, NULL, freeze,
        Synth::RESOLUTION_16_BIT, density, p, mix, out, kRingsBlockSize);
    strums += rendered_strum;
    if (b == 449) {
      before = rendered_note - 5.0f;
    }
  }
  // The first block (the strummer's own first note) and the two steps.
  CHECK(strums == 3);
  CHECK(fabsf(before) > 0.01f && fabsf(rendered_note - 12.0f - before) > 0.01f);
}

// The patch the core last received.
static rings::Patch rendered_patch;

void PatchRender(void* context, RingsSynthControls* controls, float* out,
                 float* aux, size_t size) {
  rendered_patch = controls->patch;
  StrumRender(context, controls, out, aux, size);
}

// A synth over a fresh core at noon, and one block of it. SEED is a press of
// the button when unpatched and an edge in its cable when patched.
struct Player {
  Player() : ram(0) {
    static uint16_t reverb_buffer[32768];
    synth.Init(reverb_buffer);
    synth.set_entries(&HostInit, &HostConfigure, &PatchRender);
    synth.InitVoices(ram.bytes, CoreSize(), NULL, 0.0f);
    memset(&p, 0, sizeof(p));
    p.time.base = p.size.base = p.shape.base = 0.5f;
    memset(&density, 0, sizeof(density));
    density.base = 0.5f;
    memset(&mix, 0, sizeof(mix));
    mix.dry_wet = 0.5f;
  }
  bool Block(float pitch, bool trigger, bool seed_patched) {
    stmlib::GateFlags gates[kRingsBlockSize];
    std::fill(&gates[0], &gates[kRingsBlockSize], stmlib::GATE_FLAG_LOW);
    if (trigger) {
      gates[0] = stmlib::GATE_FLAG_HIGH | stmlib::GATE_FLAG_RISING;
    }
    bool freeze[kRingsBlockSize];
    std::fill(&freeze[0], &freeze[kRingsBlockSize], false);
    (p.pitch.has_cv ? p.pitch.cv : p.pitch.base) = pitch;
    FloatFrame out[kRingsBlockSize];
    synth.Render(
        trigger && !seed_patched ? SEED_BUTTON_STATE_ON
                                 : SEED_BUTTON_STATE_OFF,
        seed_patched ? gates : NULL, freeze, Synth::RESOLUTION_16_BIT,
        density, p, mix, out, kRingsBlockSize);
    return rendered_strum;
  }
  // A CV step is heard in one block, which must not strum, and strums in the
  // next.
  bool Step(float pitch) {
    CHECK(!Block(pitch, false, false));
    return Block(pitch, false, false);
  }
  Ram ram;
  RingsSynth synth;
  Parameters p;
  ModulatedParameter density;
  Processor::MixParameters mix;
};

void TestStrumPrecedence() {
  test_checker.Start("TestStrumPrecedence");
  // Rings' strummer inhibits strums for 10 ms after one: 40 blocks of 12.
  const int inhibit = 40;
  for (int seed_patched = 0; seed_patched < 2; ++seed_patched) {
    for (int pitch_patched = 0; pitch_patched < 2; ++pitch_patched) {
      Player s;
      s.p.pitch.has_cv = pitch_patched;
      // Settle the strummer's first note.
      for (int i = 0; i < 2 * inhibit; ++i) {
        s.Block(0.0f, false, seed_patched);
      }
      // A PITCH step strums only with PITCH patched and SEED unpatched.
      s.Block(7.0f, false, seed_patched);
      const bool step = s.Block(7.0f, false, seed_patched);
      CHECK(step == (pitch_patched && !seed_patched));
      for (int i = 0; i < 2 * inhibit; ++i) {
        CHECK(!s.Block(7.0f, false, seed_patched));
      }
      // A trigger strums whatever is patched; with a step, once.
      CHECK(s.Block(7.0f, true, seed_patched));
      for (int i = 0; i < inhibit; ++i) {
        CHECK(!s.Block(i == 5 ? 0.0f : 7.0f, i == 10, seed_patched));
      }
      CHECK(s.Block(12.0f, true, seed_patched));
      for (int i = 0; i < inhibit - 1; ++i) {
        CHECK(!s.Block(12.0f, false, seed_patched));
      }
      CHECK(!s.Block(12.0f, true, seed_patched));
      s.Block(12.0f, false, seed_patched);
      // Past the inhibit, the next trigger plays.
      CHECK(s.Block(12.0f, true, seed_patched));
    }
  }
}

// TIME, SIZE and SHAPE keep following their CV between strums with the
// attenurandomizer counter-clockwise: nothing at 0 V, then it moves.
void TestRingsCvBetweenStrums() {
  test_checker.Start("TestRingsCvBetweenStrums");
  Player s;
  RandomizedParameter* knobs[3] = { &s.p.time, &s.p.size, &s.p.shape };
  for (int k = 0; k < 3; ++k) {
    knobs[k]->attenuverter = -1.0f;
    knobs[k]->has_cv = true;
  }
  stmlib::Random::Seed(1);
  CHECK(s.Block(0.0f, true, false));
  for (int b = 0; b < 100; ++b) {
    CHECK(!s.Block(0.0f, false, false));
    CHECK(rendered_patch.structure == 0.5f);
    CHECK(rendered_patch.brightness == 0.5f);
    CHECK(rendered_patch.position == 0.5f);
  }
  for (int k = 0; k < 3; ++k) {
    knobs[k]->cv = 0.3f;
  }
  int moved[3] = { 0, 0, 0 };
  for (int b = 0; b < 100; ++b) {
    CHECK(!s.Block(0.0f, false, false));
    moved[0] += rendered_patch.structure != 0.5f;
    moved[1] += rendered_patch.brightness != 0.5f;
    moved[2] += rendered_patch.position != 0.5f;
  }
  CHECK(moved[0] > 90 && moved[1] > 90 && moved[2] > 90);
}

// A PITCH step strums at the low limit too, where the drawn offset clamps
// both notes to the same one, and its note draws before it is played.
void TestRingsPitchStep() {
  test_checker.Start("TestRingsPitchStep");
  Player s;
  s.p.pitch.has_cv = true;
  s.p.pitch.attenuverter = 1.0f;
  stmlib::Random::Seed(1);
  int strums = 0;
  int clamped = 0;
  float note = kRingsFirstNote;
  for (int b = 0; b < 3100; ++b) {
    const bool strum = s.Block(b % 200 < 100 ? -48.0f : -47.0f, false, false);
    strums += strum;
    CHECK(strum == (b % 100 == 1));
    if (strum) {
      note = rendered_note;
      clamped += note == kRingsLowestNote - kRingsRootNote;
    }
    // A step under 0.4 semitone would not change a clamped note; unclamped
    // ones move with the CV only.
    CHECK(rendered_note == note);
  }
  CHECK(strums == 31);
  CHECK(clamped > 3);
}

// The power of a first strum's 100 ms in the modal resonator, and its note.
static double StrumPower(PitchScale scale, float base, float attenuverter,
    uint32_t seed, float* note) {
  Player s;
  s.synth.set_pitch_scale(scale);
  s.p.pitch.attenuverter = attenuverter;
  stmlib::Random::Seed(seed);
  double power = 0.0;
  for (int b = 0; b < 400; ++b) {
    s.Block(base, !b, true);
    for (size_t i = 0; i < kRingsBlockSize; ++i) {
      power += last_out[i] * last_out[i] + last_aux[i] * last_aux[i];
    }
  }
  *note = rendered_note;
  return power;
}

// A known limit: a random pitch that reaches the top of the range, on a
// built-in and a custom scale, strums silently; at +72 the strum sounds.
void TestRingsSilentTop() {
  test_checker.Start("TestRingsSilentTop");
  PitchScaleDefinition custom = { };
  custom.id = PITCH_SCALE_FIFTHS;
  custom.size = 1;
  custom.period = 23.0f;
  for (int c = 0; c < 2; ++c) {
    if (c) {
      ConfigurePitchScales(&custom, 1, true);
    }
    const PitchScale scale = c ? PITCH_SCALE_FIFTHS : PITCH_SCALE_MAJOR;
    float note;
    const double normal = StrumPower(scale, 72.0f, 0.0f, 1, &note);
    CHECK(normal > 0.01);
    double top = -1.0;
    for (uint32_t i = 1; i <= 64 && top < 0.0; ++i) {
      const double power = StrumPower(
          scale, 72.0f, 1.0f, i * 2654435761u, &note);
      if (note == kRingsHighestNote - kRingsRootNote) {
        top = power;
      }
    }
    CHECK(top >= 0.0 && top < 1e-9 * normal);
  }
  ConfigurePitchScales(NULL, 0, false);
}

// A voice rebuild forgets both quantizers' notes with the strummer's: the
// first PITCH note after it strums and sounds as after power-up.
void TestRingsReentryStrum() {
  test_checker.Start("TestRingsReentryStrum");
  for (int rebuilt = 0; rebuilt < 2; ++rebuilt) {
    Player s;
    s.p.pitch.has_cv = true;
    s.synth.set_pitch_scale(PITCH_SCALE_CHROMATIC);
    if (rebuilt) {
      CHECK(!s.Block(69.0f, false, false));
      s.synth.InitVoices(s.ram.bytes, CoreSize(), NULL, 0.0f);
    }
    // Within 1/16 semitone past 69's midpoint: held if 69 is remembered.
    CHECK(s.Step(69.54f));
    CHECK(rendered_note == 70.0f);
  }
}

// A CV step strums one block after it is heard, so that no block quantizes
// twice: the old note sounds until then, and the strum takes PITCH as it is.
void TestRingsStepStrumsNextBlock() {
  test_checker.Start("TestRingsStepStrumsNextBlock");
  Player s;
  s.p.pitch.has_cv = true;
  s.synth.set_pitch_scale(PITCH_SCALE_CHROMATIC);
  for (int b = 0; b < 2 * kRingsInhibitBlocks; ++b) {
    s.Block(0.0f, false, false);
  }
  CHECK(!s.Block(7.0f, false, false));
  CHECK(rendered_note == 0.0f);
  CHECK(s.Block(12.0f, false, false));
  CHECK(rendered_note == 12.0f);
  for (int b = 0; b < 2 * kRingsInhibitBlocks; ++b) {
    CHECK(!s.Block(12.0f, false, false));
  }
  // A trigger in the strum's block is the same strum.
  CHECK(!s.Block(7.0f, false, false));
  CHECK(s.Block(7.0f, true, false));
  for (int b = 0; b < 2 * kRingsInhibitBlocks; ++b) {
    CHECK(!s.Block(7.0f, false, false));
  }
  // A rebuild forgets a step not yet strummed.
  CHECK(!s.Block(12.0f, false, false));
  s.synth.InitVoices(s.ram.bytes, CoreSize(), NULL, 0.0f);
  CHECK(!s.Block(69.0f, false, false));

  // A step is dropped if SEED is patched, or PITCH unpatched, when it would
  // strum: the next SEED edge strums at once.
  for (int unpatched = 0; unpatched < 2; ++unpatched) {
    Player d;
    d.p.pitch.has_cv = true;
    for (int b = 0; b < 2 * kRingsInhibitBlocks; ++b) {
      d.Block(0.0f, false, false);
    }
    CHECK(!d.Block(7.0f, false, false));
    d.p.pitch.has_cv = !unpatched;
    CHECK(!d.Block(7.0f, false, !unpatched));
    CHECK(d.Block(7.0f, true, true));
  }
}

// As stock Rings' Part, a strum's new note retunes the voice it takes while
// that voice still rings: at once in one voice, when the voices wrap in two.
void TestRingsStrumRetunesVoice() {
  test_checker.Start("TestRingsStrumRetunesVoice");
  const size_t kWindow = 400;
  static float window[2][kWindow * kRingsBlockSize];
  for (int polyphony = 1; polyphony <= 2; ++polyphony) {
    for (int random = 0; random < 2; ++random) {
      Player s;
      s.p.pitch.attenuverter = random;
      s.mix.dry_wet = 1.0f;  // The longest damping.
      s.synth.set_polyphony(polyphony);
      s.synth.InitVoices(s.ram.bytes, CoreSize(), NULL, 0.0f);
      stmlib::Random::Seed(1);
      float first = 0.0f;
      float tail = 0.0f;
      for (int strum = 0; strum < 3; ++strum) {
        for (size_t b = 0; b < kWindow; ++b) {
          CHECK(s.Block(0.0f, !b, true) == !b);
          for (size_t i = 0; i < kRingsBlockSize; ++i) {
            window[0][b * kRingsBlockSize + i] = last_out[i];
            window[1][b * kRingsBlockSize + i] = last_aux[i];
          }
        }
        if (!strum) {
          first = rendered_note;
        } else {
          CHECK(random ? fabsf(rendered_note - first) > 2.0f
                       : rendered_note == first);
        }
        // The power left at the first note's frequency.
        const float frequency = 440.0f / kSynthSampleRate * powf(
            2.0f, (first + kRingsRootNote - 69.0f) / 12.0f);
        float power = 0.0f;
        for (int c = 0; c < 2; ++c) {
          power += Goertzel(window[c], kWindow * kRingsBlockSize, frequency);
        }
        if (!strum) {
          tail = power;
        } else if (random && (polyphony == 1 || strum == 2)) {
          CHECK(power < 0.2f * tail);  // Its voice took the new note.
        } else {
          CHECK(power > 0.5f * tail);
        }
      }
    }
  }
}

// A known limit: a snap past either end of Rings' range plays the limit, off
// the scale. PITCH sweeps across each end of each built-in scale.
void TestRingsPitchScaleRange() {
  test_checker.Start("TestRingsPitchScaleRange");
  const float ends[2] = {
      kRingsLowestNote - kRingsRootNote, kRingsHighestNote - kRingsRootNote };
  // The worst distance from the scale in semitones, bottom and top.
  const float limit[PITCH_SCALE_LAST - 1][2] = {
    { 0.41f, 0.33f }, { 0.59f, 0.33f }, { 0.59f, 0.33f },
    { 0.59f, 0.33f }, { 0.59f, 0.33f }, { 0.59f, 0.33f },
    { 0.65f, 0.39f }, { 0.61f, 0.35f }, { 0.61f, 0.35f },
  };
  for (int scale = PITCH_SCALE_CHROMATIC; scale < PITCH_SCALE_LAST; ++scale) {
    const PitchScale s = static_cast<PitchScale>(scale);
    float worst[2] = { 0.0f, 0.0f };
    for (int end = 0; end < 2; ++end) {
      Player player;
      player.synth.set_pitch_scale(s);
      for (int i = -2400; i <= 2400; ++i) {
        player.Block(ends[end] + 0.01f * i, false, false);
        worst[end] = max(worst[end],
            fabsf(rendered_note - QuantizePitch(rendered_note, s)));
      }
    }
    CHECK(fabsf(worst[0] - limit[scale - 1][0]) < 0.005f);
    CHECK(fabsf(worst[1] - limit[scale - 1][1]) < 0.005f);
  }
}

// PITCH CV moving below the range is one note: it strums no further.
void TestRingsStepBelowRange() {
  test_checker.Start("TestRingsStepBelowRange");
  for (int scale = 0; scale < 2; ++scale) {
    Player s;
    s.p.pitch.has_cv = true;
    s.synth.set_pitch_scale(scale ? PITCH_SCALE_CHROMATIC : PITCH_SCALE_OFF);
    int strums = 0;
    for (int b = 0; b < 800; ++b) {
      strums += s.Block(b % 200 < 100 ? -54.0f : -56.0f, false, false);
    }
    CHECK(strums == 1);  // From the strummer's first note.
  }
}

// A step that moves the sounding note strums, at the bottom of the range too,
// where the snap comes before the limit: -56 on Pelog sounds as the limit.
void TestRingsPelogStep() {
  test_checker.Start("TestRingsPelogStep");
  Player s;
  s.p.pitch.has_cv = true;
  s.synth.set_pitch_scale(PITCH_SCALE_PELOG);
  for (int b = 0; b < 100; ++b) {
    s.Block(-56.0f, false, false);
  }
  CHECK(rendered_note == kRingsLowestNote - kRingsRootNote);
  CHECK(s.Step(-54.0f));
  CHECK(rendered_note > kRingsLowestNote - kRingsRootNote + 0.4f);
}

// The step detector hears the sounding note: after a random note on Chromatic,
// with the attenurandomizer then at noon, a small CV move that changes the
// note strums.
void TestRingsStepAfterRandom() {
  test_checker.Start("TestRingsStepAfterRandom");
  Player s;
  s.p.pitch.has_cv = true;
  s.p.pitch.attenuverter = 1.0f / 12.0f;
  s.synth.set_pitch_scale(PITCH_SCALE_CHROMATIC);
  stmlib::Random::Seed(1);
  for (int strum = 0; strum < 64 && (!strum || rendered_note != 1.0f);
       ++strum) {
    s.Block(0.0f, true, false);
    for (int b = 0; b < 2 * kRingsInhibitBlocks; ++b) {
      s.Block(0.0f, false, false);
    }
  }
  CHECK(rendered_note == 1.0f);
  s.p.pitch.attenuverter = 0.0f;
  s.Block(0.53f, true, false);
  for (int b = 0; b < 2 * kRingsInhibitBlocks; ++b) {
    s.Block(0.53f, false, false);
  }
  CHECK(rendered_note == 1.0f);  // Held by the hysteresis.
  CHECK(s.Step(0.43f));
  CHECK(rendered_note == 0.0f);
}

// PITCH crossing the range limit, the note staying at it, is no step.
void TestRingsStepAcrossLimit() {
  test_checker.Start("TestRingsStepAcrossLimit");
  Player s;
  s.p.pitch.has_cv = true;
  s.synth.set_pitch_scale(PITCH_SCALE_CHROMATIC);
  const float pitches[3] = { -53.55f, -56.0f, -53.55f };
  for (int i = 0; i < 3; ++i) {
    for (int b = 0; b < 2 * kRingsInhibitBlocks; ++b) {
      CHECK(s.Block(pitches[i], false, false) == (!i && b == 1));
      // The strummer's first note sounds until the first strum.
      CHECK((!i && !b) || rendered_note == kRingsLowestNote - kRingsRootNote);
    }
  }
}

// The quantizer's note moves only to what sounds. Chromatic holds 0; a SEED
// edge at +1 whose draw brings the note within 0's hysteresis stays on 0.
void TestRingsStrumCommitsOnce() {
  test_checker.Start("TestRingsStrumCommitsOnce");
  Player s;
  s.p.pitch.has_cv = true;
  s.synth.set_pitch_scale(PITCH_SCALE_CHROMATIC);
  for (int b = 0; b < 2 * kRingsInhibitBlocks; ++b) {
    s.Block(0.0f, false, false);
  }
  s.p.pitch.attenuverter = 1.0f / 12.0f;
  // A seed whose draw lands the strum between +0.44 and +0.56 semitone.
  RandomizedParameter pitch = s.p.pitch;
  pitch.AddCv();
  pitch.base += 1.0f;
  uint32_t seed = 0;
  float drawn;
  do {
    stmlib::Random::Seed(++seed);
    drawn = pitch.value(NULL, 0, 24.0f, false);
  } while (seed < 100000 && (drawn < 0.45f || drawn > 0.55f));
  stmlib::Random::Seed(seed);
  CHECK(s.Step(1.0f));
  CHECK(rendered_note == 0.0f);

  // With no strum, the note heard is the one kept: a new scale is taken up
  // at once, and the hysteresis holds from there.
  Player held;
  held.p.pitch.has_cv = true;
  held.synth.set_pitch_scale(PITCH_SCALE_CHROMATIC);
  for (int b = 0; b < 2 * kRingsInhibitBlocks; ++b) {
    held.Block(0.49f, false, false);
  }
  ForgetQuantizedNotes();  // As SysTick does when it publishes a scale.
  CHECK(!held.Block(0.49f, false, false));
  // Two blocks: a step heard here would strum in the second.
  for (int b = 0; b < 2; ++b) {
    CHECK(!held.Block(0.54f, false, false));
  }
  CHECK(rendered_note == 0.0f);
}

// Random pitch steps is granular's: a strum draws the same note with the
// setting's state (the Recent notes list) live as without it.
void TestRingsIgnoresRandomSteps() {
  test_checker.Start("TestRingsIgnoresRandomSteps");
  float notes[2][4];
  for (int recent = 0; recent < 2; ++recent) {
    Player s;
    s.p.pitch.attenuverter = -1.0f;
    if (recent) {
      RememberNote(RANDOM_INTERVALS_RECENT_NOTES, true, 5.0f, 1.0f, 0);
      RememberNote(RANDOM_INTERVALS_RECENT_NOTES, true, 5.0f, 1.0f, 100000);
      CHECK(NewestNote(-99.0f) == 5.0f);
    }
    stmlib::Random::Seed(1);
    for (int strum = 0; strum < 4; ++strum) {
      for (int b = 0; b < 2 * kRingsInhibitBlocks; ++b) {
        s.Block(0.0f, b == 0, true);
      }
      notes[recent][strum] = rendered_note;
    }
  }
  RememberNote(RANDOM_INTERVALS_OFF, false, 0.0f, 0.0f, 0);
  for (int strum = 0; strum < 4; ++strum) {
    CHECK(notes[0][strum] == notes[1][strum]);
  }
  CHECK(notes[0][0] != notes[0][1]);
}

void TestRingsSynthApp() {
  test_checker.Start("TestRingsSynthApp");
  const PlaitsBlobSynthHeader good = SynthHeader();
  CHECK(RingsSynth::Fits(Bytes(good), CoreSize()));
  CHECK(!RingsSynth::Fits(Bytes(good), CoreSize() - 1));
  CHECK(!RingsSynth::Fits(NULL, 1 << 20));
  PlaitsBlobSynthHeader bad = good;
  bad.block_size = 24;
  CHECK(!RingsSynth::Fits(Bytes(bad), 1 << 20));
  bad = good;
  bad.controls_size = 40;
  CHECK(!RingsSynth::Fits(Bytes(bad), 1 << 20));
  bad = good;
  bad.id = 2;
  CHECK(!RingsSynth::Fits(Bytes(bad), 1 << 20));
  bad = good;
  bad.kind = kPlaitsBlobKindModel;
  CHECK(!RingsSynth::Fits(Bytes(bad), 1 << 20));

  static uint16_t reverb_buffer[32768];
  Ram ram(kPoison);
  RingsSynth synth;
  synth.Init(reverb_buffer);
  synth.set_entries(&HostInit, &HostConfigure, &HostRender);
  synth.set_polyphony(2);
  configure_calls = render_calls = 0;
  synth.InitVoices(ram.bytes, CoreSize(), NULL, 0.0f);
  CHECK(configure_calls == 1);
  CHECK(!synth.configure_pending());

  Parameters p;
  memset(&p, 0, sizeof(p));
  p.time.base = p.size.base = p.shape.base = 0.5f;
  ModulatedParameter density;
  memset(&density, 0, sizeof(density));
  density.base = 0.5f;
  Processor::MixParameters mix;
  memset(&mix, 0, sizeof(mix));
  mix.dry_wet = 0.7f;
  mix.reverb_amount = 0.2f;
  bool freeze[kRingsBlockSize];
  std::fill(&freeze[0], &freeze[kRingsBlockSize], false);
  FloatFrame out[kRingsBlockSize];
  float peak = 0.0f;
  // SEED presses strum; nothing reconfigures while the zone holds.
  for (int b = 0; b < 2000; ++b) {
    const SeedButtonState seed = b % 400 == 0
        ? SEED_BUTTON_STATE_ON : SEED_BUTTON_STATE_OFF;
    synth.Render(seed, NULL, freeze, Synth::RESOLUTION_16_BIT, density, p,
                 mix, out, kRingsBlockSize);
    for (size_t i = 0; i < kRingsBlockSize; ++i) {
      peak = max(peak, fabsf(out[i].l) + fabsf(out[i].r));
    }
  }
  CHECK(peak > 0.01f);
  CHECK(render_calls == 2000);
  CHECK(configure_calls == 1);
  CHECK(!synth.configure_pending());

  // A new zone is requested only once held 30 ms; render never applies it.
  mix.feedback = 1.0f;
  for (int b = 0; b < kRingsSettleBlocks; ++b) {
    synth.Render(SEED_BUTTON_STATE_OFF, NULL, freeze,
                 Synth::RESOLUTION_16_BIT, density, p, mix, out,
                 kRingsBlockSize);
    CHECK(!synth.configure_pending());
  }
  synth.Render(SEED_BUTTON_STATE_OFF, NULL, freeze, Synth::RESOLUTION_16_BIT,
               density, p, mix, out, kRingsBlockSize);
  CHECK(synth.configure_pending());
  CHECK(configure_calls == 1);
  // A move during the fade withdraws the request until it settles again.
  mix.feedback = 0.0f;
  synth.Render(SEED_BUTTON_STATE_OFF, NULL, freeze, Synth::RESOLUTION_16_BIT,
               density, p, mix, out, kRingsBlockSize);
  CHECK(!synth.configure_pending());
  synth.Configure();
  CHECK(configure_calls == 1);
  mix.feedback = 1.0f;
  for (int b = 0; b <= kRingsSettleBlocks; ++b) {
    synth.Render(SEED_BUTTON_STATE_OFF, NULL, freeze,
                 Synth::RESOLUTION_16_BIT, density, p, mix, out,
                 kRingsBlockSize);
  }
  CHECK(synth.configure_pending());
  synth.Configure();
  CHECK(configure_calls == 2);
  CHECK(!synth.configure_pending());
  void* core = ram.bytes;
  CHECK(CoreTarget(core).core == RINGS_CORE_STRING_SYNTH);
  CHECK(CoreTarget(core).fx == 5 && CoreTarget(core).polyphony == 2);

  // A sweep through several zones configures once, after it settles.
  for (int b = 0; b < 600; ++b) {
    mix.feedback = b < 300 ? float(b) / 300.0f : 0.1f;
    synth.Render(SEED_BUTTON_STATE_OFF, NULL, freeze,
                 Synth::RESOLUTION_16_BIT, density, p, mix, out,
                 kRingsBlockSize);
    if (synth.configure_pending()) {
      synth.Configure();
    }
  }
  CHECK(configure_calls == 3);
  CHECK(CoreTarget(core).core == RINGS_CORE_PART);
  CHECK(CoreTarget(core).model == 1);

  // Polyphony 4 through feature 42's value.
  synth.set_polyphony(4);
  for (int b = 0; b <= kRingsSettleBlocks; ++b) {
    synth.Render(SEED_BUTTON_STATE_OFF, NULL, freeze,
                 Synth::RESOLUTION_16_BIT, density, p, mix, out,
                 kRingsBlockSize);
  }
  CHECK(synth.configure_pending());
  synth.Configure();
  CHECK(CoreTarget(core).polyphony == 4);

  // Rings' own output, quantized, times one gain: no other change while
  // the limiters idle (a fresh synth, no reverb, width off: Rings' pair).
  Ram exact_ram(0);
  RingsSynth exact;
  static uint16_t exact_reverb[32768];
  exact.Init(exact_reverb);
  exact.set_entries(&HostInit, &HostConfigure, &HostRender);
  exact.InitVoices(exact_ram.bytes, CoreSize(), NULL, 2.5f / 12.0f);
  mix.feedback = 2.5f / 12.0f;
  mix.reverb_amount = 0.0f;
  float worst = 0.0f;
  float loudest = 0.0f;
  float loudest_aux = 0.0f;
  for (int b = 0; b < 400; ++b) {
    exact.Render(b % 100 ? SEED_BUTTON_STATE_OFF : SEED_BUTTON_STATE_ON,
                 NULL, freeze, Synth::RESOLUTION_16_BIT, density, p, mix,
                 out, kRingsBlockSize);
    for (size_t i = 0; i < kRingsBlockSize && b >= 10; ++i) {
      const float a = float(int32_t(last_out[i] * 65536.0f)) / 65536.0f;
      const float c = float(int32_t(last_aux[i] * 65536.0f)) / 65536.0f;
      worst = max(worst, fabsf(out[i].l - a * kRingsGain));
      worst = max(worst, fabsf(out[i].r - c * kRingsGain));
      loudest = max(loudest, fabsf(out[i].l));
      loudest_aux = max(loudest_aux, fabsf(c));
    }
  }
  CHECK(loudest > 0.05f && loudest < 0.9f);
  CHECK(loudest_aux > 0.01f);
  CHECK(worst < 1e-6f);

  // Unbound: silence, never a call.
  RingsSynth unbound;
  unbound.Init(reverb_buffer);
  const uint32_t calls = render_calls;
  unbound.Render(SEED_BUTTON_STATE_ON, NULL, freeze, Synth::RESOLUTION_16_BIT,
                 density, p, mix, out, kRingsBlockSize);
  CHECK(render_calls == calls && out[0].l == 0.0f && out[0].r == 0.0f);
}

// A full-scale change moves a smoothed setting this far in one block.
const float kRingsControlStep = 0.00501f;

// TIME, SIZE and SHAPE attenurandomizers move smoothly (#570).
void TestRingsRandomWalk() {
  test_checker.Start("TestRingsRandomWalk");
  float Patch::*const control[3] = {
      &Patch::structure, &Patch::brightness, &Patch::position };
  static uint16_t reverb_buffer[32768];
  Ram ram(kPoison);
  ModulatedParameter density;
  memset(&density, 0, sizeof(density));
  density.base = 0.5f;
  Processor::MixParameters mix;
  memset(&mix, 0, sizeof(mix));
  bool freeze[kRingsBlockSize];
  std::fill(&freeze[0], &freeze[kRingsBlockSize], false);
  FloatFrame out[kRingsBlockSize];
  // Unpatched CW, unpatched CCW, CV with CCW; then CV with CW.
  for (int pass = 0; pass < 4; ++pass) {
    RingsSynth synth;
    synth.Init(reverb_buffer);
    synth.set_entries(&HostInit, &HostConfigure, &PatchRender);
    synth.InitVoices(ram.bytes, CoreSize(), NULL, 0.0f);
    Parameters p;
    memset(&p, 0, sizeof(p));
    RandomizedParameter* parameter[3] = { &p.time, &p.size, &p.shape };
    for (int i = 0; i < 3; ++i) {
      parameter[i]->base = 0.5f;
      parameter[i]->attenuverter = pass == 0 ? 1.0f : pass == 3 ? 0.4f : -1.0f;
      parameter[i]->has_cv = pass >= 2;
      parameter[i]->cv = 0.5f;
    }
    float previous[3], low[3], high[3], step[3] = { 0 };
    // Eight seconds: two periods of the slow walk.
    for (int block = 0; block < 32000; ++block) {
      synth.Render(SEED_BUTTON_STATE_OFF, NULL, freeze,
          Synth::RESOLUTION_16_BIT, density, p, mix, out, kRingsBlockSize);
      for (int i = 0; i < 3; ++i) {
        const float value = rendered_patch.*control[i];
        // max() and min() would drop a NaN.
        CHECK(value >= 0.0f && value <= 1.0f);
        if (block) {
          step[i] = max(step[i], fabsf(value - previous[i]));
        }
        // The range, once settled from Init.
        if (block <= 2000) {
          previous[i] = low[i] = high[i] = value;
        }
        low[i] = min(low[i], value);
        high[i] = max(high[i], value);
        previous[i] = value;
      }
    }
    for (int i = 0; i < 3; ++i) {
      CHECK(step[i] < kRingsControlStep);
      if (pass < 3) {
        CHECK(high[i] - low[i] > 0.25f);
      } else {
        // Clockwise, the CV is only attenuated, as before.
        CHECK(high[i] - low[i] < 1e-4f);
        CHECK(fabsf(low[i] - 0.7f) < 1e-4f);
      }
    }
  }
}

// A knob step follows Rings' 50 ms time constant (rings/cv_scaler.cc:51), and
// patching or unplugging a jack while the tail sounds glides to the new setting.
void TestRingsControlSmoothing() {
  test_checker.Start("TestRingsControlSmoothing");
  float Patch::*const control[3] = {
      &Patch::structure, &Patch::brightness, &Patch::position };
  static uint16_t reverb_buffer[32768];
  Ram ram(kPoison);
  ModulatedParameter density;
  memset(&density, 0, sizeof(density));
  density.base = 0.5f;
  Processor::MixParameters mix;
  memset(&mix, 0, sizeof(mix));
  bool freeze[kRingsBlockSize];
  std::fill(&freeze[0], &freeze[kRingsBlockSize], false);
  FloatFrame out[kRingsBlockSize];
  for (int jack = 0; jack < 2; ++jack) {
    RingsSynth synth;
    synth.Init(reverb_buffer);
    synth.set_entries(&HostInit, &HostConfigure, &PatchRender);
    synth.InitVoices(ram.bytes, CoreSize(), NULL, 0.0f);
    Parameters p;
    memset(&p, 0, sizeof(p));
    RandomizedParameter* parameter[3] = { &p.time, &p.size, &p.shape };
    for (int i = 0; i < 3; ++i) {
      parameter[i]->base = jack ? 0.5f : 0.0f;
      parameter[i]->attenuverter = jack ? 1.0f : 0.0f;
    }
    // By now the first walk, clockwise, is near its top.
    for (int block = 0; block < 900; ++block) {
      synth.Render(block ? SEED_BUTTON_STATE_OFF : SEED_BUTTON_STATE_ON,
          NULL, freeze, Synth::RESOLUTION_16_BIT, density, p, mix, out,
          kRingsBlockSize);
    }
    float previous[3];
    for (int i = 0; i < 3; ++i) {
      previous[i] = rendered_patch.*control[i];
      CHECK(jack ? previous[i] > 0.75f : previous[i] == 0.0f);
      // A 0 V cable into each CV, or each knob fully clockwise.
      parameter[i]->has_cv = jack;
      parameter[i]->base = jack ? 0.5f : 1.0f;
    }
    float step[3] = { 0 };
    for (int block = 1; block <= 4000; ++block) {
      synth.Render(SEED_BUTTON_STATE_OFF, NULL, freeze,
          Synth::RESOLUTION_16_BIT, density, p, mix, out, kRingsBlockSize);
      for (int i = 0; i < 3; ++i) {
        const float value = rendered_patch.*control[i];
        step[i] = max(step[i], fabsf(value - previous[i]));
        previous[i] = value;
        // 50 ms is 200 blocks here, 100 of Rings' blocks of 24.
        if (!jack && block == 200) {
          CHECK(fabsf(value - (1.0f - powf(0.99f, 100.0f))) < 0.005f);
        }
      }
    }
    for (int i = 0; i < 3; ++i) {
      CHECK(step[i] < kRingsControlStep);
      // Rings stops structure short of 1.
      CHECK(fabsf(previous[i] - (jack ? 0.5f : 1.0f)) < 1e-3f);
    }
    if (!jack) {
      continue;
    }
    // A CV to the far end from the walk, then the cable unplugged.
    for (int i = 0; i < 3; ++i) {
      parameter[i]->cv = -0.5f;
    }
    for (int block = 0; block < 4000; ++block) {
      synth.Render(SEED_BUTTON_STATE_OFF, NULL, freeze,
          Synth::RESOLUTION_16_BIT, density, p, mix, out, kRingsBlockSize);
    }
    for (int i = 0; i < 3; ++i) {
      previous[i] = rendered_patch.*control[i];
      CHECK(previous[i] < 1e-3f);
      parameter[i]->has_cv = false;
      step[i] = 0.0f;
    }
    for (int block = 0; block < 400; ++block) {
      synth.Render(SEED_BUTTON_STATE_OFF, NULL, freeze,
          Synth::RESOLUTION_16_BIT, density, p, mix, out, kRingsBlockSize);
      for (int i = 0; i < 3; ++i) {
        const float value = rendered_patch.*control[i];
        step[i] = max(step[i], fabsf(value - previous[i]));
        previous[i] = value;
      }
    }
    for (int i = 0; i < 3; ++i) {
      CHECK(step[i] < kRingsControlStep);
      // Far enough that an unsmoothed return would have stepped.
      CHECK(previous[i] > 0.5f);
    }
  }
}

// On entry to Rings, the first block already plays the panel's settings.
void TestRingsEntry() {
  test_checker.Start("TestRingsEntry");
  static uint16_t reverb_buffer[32768];
  Ram ram(kPoison);
  ModulatedParameter density;
  memset(&density, 0, sizeof(density));
  density.base = 0.5f;
  Processor::MixParameters mix;
  memset(&mix, 0, sizeof(mix));
  bool freeze[kRingsBlockSize];
  std::fill(&freeze[0], &freeze[kRingsBlockSize], false);
  FloatFrame out[kRingsBlockSize];
  RingsSynth synth;
  synth.Init(reverb_buffer);
  synth.set_entries(&HostInit, &HostConfigure, &PatchRender);
  Parameters p;
  memset(&p, 0, sizeof(p));
  // The first entry, then another with the knobs moved meanwhile.
  for (int entry = 0; entry < 2; ++entry) {
    const float knob = entry ? 0.25f : 1.0f;
    p.time.base = p.size.base = p.shape.base = knob;
    synth.InitVoices(ram.bytes, CoreSize(), NULL, 0.0f);
    synth.Render(SEED_BUTTON_STATE_ON, NULL, freeze,
        Synth::RESOLUTION_16_BIT, density, p, mix, out, kRingsBlockSize);
    CHECK(fabsf(rendered_patch.structure - knob) < 1e-3f);
    CHECK(fabsf(rendered_patch.brightness - knob) < 1e-6f);
    CHECK(fabsf(rendered_patch.position - knob) < 1e-6f);
  }
}

// TIME, SIZE and SHAPE as three paths feed them to Rings' core: through the
// synth, through Rings' own one-pole (rings/cv_scaler.cc:51 and :171, 0.01
// every 24 samples), and unfiltered.
struct Trajectory {
  float value[3];
};

const int kStockBlocks = 40000;
const int kJackBlock = 4000;

// The largest step a change of controls makes at a block's first sample: the
// block's output there against the same core state with the controls held.
// Under the walk, then from the jack on.
void Edges(int zone, const vector<Trajectory>& t, float* walk, float* jack) {
  Ram ram(0);
  void* core = ram.Build();
  RingsSynth synth;
  synth.Init();
  RingsSynthTarget target;
  synth.ComputeTarget((zone + 0.5f) / 12.0f, 1, &target);
  vector<uint8_t> state(CoreSize());
  stmlib::Random::Seed(1);
  RingsSynthControls c, held;
  *walk = *jack = 0.0f;
  for (int block = 0; block < kStockBlocks; ++block) {
    synth.ComputeControls(0.0f, t[block].value[0], t[block].value[1],
        t[block].value[2], 0.8f, false, block % 1500 == 0, false, &c);
    if (!block) {
      CHECK(HostConfigure(core, &target, &c, true));
      held = c;
    }
    float out[kRingsBlockSize];
    float aux[kRingsBlockSize];
    // The new chord in both: a chord change is a new note, not a setting.
    held.performance_state = c.performance_state;
    const uint32_t random = stmlib::Random::state();
    memcpy(&state[0], ram.bytes, CoreSize());
    RingsSynthControls previous = held;
    HostRender(core, &previous, out, aux, kRingsBlockSize);
    const float held_out = out[0];
    const float held_aux = aux[0];
    memcpy(ram.bytes, &state[0], CoreSize());
    stmlib::Random::Seed(random);
    held = c;
    HostRender(core, &c, out, aux, kRingsBlockSize);
    // Once settled from Init.
    if (block >= 1000) {
      float* largest = block < kJackBlock ? walk : jack;
      *largest = max(*largest, fabsf(out[0] - held_out));
      *largest = max(*largest, fabsf(aux[0] - held_aux));
    }
    // max() would drop a NaN.
    CHECK(fabsf(out[0] - held_out) < 100.0f);
    CHECK(fabsf(aux[0] - held_aux) < 100.0f);
  }
}

// The walk, then CV jumps on patched inputs while tails sound: no larger step
// at a block's edge than stock Rings' smoothing gives, in every
// FEEDBACK zone. The stock path updates every 24 samples, on this core's blocks
// of 12.
void TestRingsShapeStep() {
  test_checker.Start("TestRingsShapeStep");
  static uint16_t reverb_buffer[32768];
  vector<Trajectory> raw(kStockBlocks);
  vector<Trajectory> ours(kStockBlocks);
  vector<Trajectory> stock(kStockBlocks);
  {
    Ram ram(0);
    RingsSynth synth;
    synth.Init(reverb_buffer);
    synth.set_entries(&HostInit, &HostConfigure, &PatchRender);
    synth.InitVoices(ram.bytes, CoreSize(), NULL, 0.0f);
    Parameters p;
    memset(&p, 0, sizeof(p));
    p.time.has_cv = p.size.has_cv = p.shape.has_cv = true;
    p.time.attenuverter = p.size.attenuverter = p.shape.attenuverter = 1.0f;
    RandomizedParameter* parameter[3] = { &p.time, &p.size, &p.shape };
    RandomWalkModulation modulation[3];
    RandomizedParameter unpatched;
    memset(&unpatched, 0, sizeof(unpatched));
    unpatched.base = 0.5f;
    unpatched.attenuverter = 1.0f;
    ModulatedParameter density;
    memset(&density, 0, sizeof(density));
    density.base = 0.5f;
    Processor::MixParameters mix;
    memset(&mix, 0, sizeof(mix));
    bool freeze[kRingsBlockSize];
    std::fill(&freeze[0], &freeze[kRingsBlockSize], false);
    FloatFrame out[kRingsBlockSize];
    float smoothed[3] = { 0.0f };
    stmlib::Random::Seed(1);
    for (int i = 0; i < 3; ++i) {
      modulation[i].Init(1.01f / kSynthSampleRate);
    }
    for (int block = 0; block < kStockBlocks; ++block) {
      for (int i = 0; i < 3; ++i) {
        // The attenurandomizer's walk; then CV jumps, to the far end and back.
        raw[block].value[i] = block < kJackBlock
            ? unpatched.value(&modulation[i], kRingsBlockSize, 1.0f, true)
            : (block - kJackBlock) / 701 % 2
                ? raw[kJackBlock - 1].value[i]
                : raw[kJackBlock - 1].value[i] < 0.5f ? 1.0f : 0.0f;
        parameter[i]->cv = raw[block].value[i];
      }
      synth.Render(SEED_BUTTON_STATE_OFF, NULL, freeze,
          Synth::RESOLUTION_16_BIT, density, p, mix, out, kRingsBlockSize);
      ours[block].value[0] = rendered_patch.structure;
      ours[block].value[1] = rendered_patch.brightness;
      ours[block].value[2] = rendered_patch.position;
      for (int i = 0; i < 3; ++i) {
        // Both start where the knobs are.
        if (!block) {
          smoothed[i] = raw[block].value[i];
        } else if (!(block & 1)) {
          ONE_POLE(smoothed[i], raw[block].value[i], 0.01f);
        }
        stock[block].value[i] = smoothed[i];
      }
    }
  }
  // The CV jump moves every setting far.
  for (int i = 0; i < 3; ++i) {
    const float before = raw[kJackBlock - 1].value[i];
    CHECK(fabsf(raw[kJackBlock].value[i] - before) >= 0.5f);
  }
  for (int zone = 0; zone < kNumRingsZones; ++zone) {
    float walk[4], jack[4];
    const vector<Trajectory>* path[4] = { &stock, &stock, &ours, &raw };
    for (int i = 0; i < 4; ++i) {
      Edges(zone, *path[i], &walk[i], &jack[i]);
    }
    // Stock against itself.
    CHECK(walk[0] == walk[1] && jack[0] == jack[1]);
    CHECK(walk[2] > 0.0f && walk[2] <= walk[0]);
    CHECK(jack[2] <= jack[0]);
    // Unfiltered, the CV jumps step the effects' gains and coefficients.
    if (zone >= kNumRingsModels) {
      CHECK(jack[3] > 2.0f * jack[0]);
    }
  }
}

// Full wet leaves what drives Bloom's onsets, and so its decay.
void TestReverbFullWetBloom() {
  test_checker.Start("TestReverbFullWetBloom");
  static uint16_t reverb_buffer[32768];
  float peaks[2] = { 0.0f, 0.0f };
  for (int full = 0; full < 2; ++full) {
    stmlib::Random::Seed(1);
    Reverb::set_full_wet(full);
    Ram ram(0);
    RingsSynth synth;
    memset(reverb_buffer, 0, sizeof(reverb_buffer));
    synth.Init(reverb_buffer);
    synth.set_entries(&HostInit, &HostConfigure, &HostRender);
    synth.InitVoices(ram.bytes, CoreSize(), NULL, 0.0f);
    synth.SetReverbCharacter(REVERB_BLOOM, true);
    Parameters p;
    memset(&p, 0, sizeof(p));
    p.time.base = p.size.base = p.shape.base = 0.5f;
    ModulatedParameter density;
    memset(&density, 0, sizeof(density));
    density.base = 0.5f;
    Processor::MixParameters mix;
    memset(&mix, 0, sizeof(mix));
    mix.dry_wet = 0.7f;
    mix.reverb_amount = 0.8f;
    bool freeze[kRingsBlockSize];
    std::fill(&freeze[0], &freeze[kRingsBlockSize], false);
    FloatFrame out[kRingsBlockSize];
    for (int b = 0; b < 400; ++b) {
      synth.RenderCharacter(
          b % 100 ? SEED_BUTTON_STATE_OFF : SEED_BUTTON_STATE_ON, NULL,
          freeze, Synth::RESOLUTION_16_BIT, density, p, mix, out,
          kRingsBlockSize);
      peaks[full] += synth.reverb_character_.peak;
    }
  }
  CHECK(peaks[0] > 0.0f);
  CHECK(peaks[0] == peaks[1]);
  Reverb::set_full_wet(false);
}

// RINGS-SYNTH-PLAN.md section 7: every availability against each selection.
void TestSynthChoice() {
  test_checker.Start("TestSynthChoice");
  for (int wave = 0; wave < 2; ++wave) {
    for (int plaits = 0; plaits < 2; ++plaits) {
      for (int rings = 0; rings < 2; ++rings) {
        const uint8_t set = SynthMask(wave, plaits, rings);
        const SynthEngine fallback = wave ? SYNTH_BEADS
            : plaits ? SYNTH_PLAITS : SYNTH_SILENT;
        CHECK(EffectiveSynth(SYNTH_RINGS, set) ==
              (rings ? SYNTH_RINGS : fallback));
        CHECK(EffectiveSynth(SYNTH_BEADS, set) ==
              (wave ? SYNTH_BEADS : fallback));
        CHECK(EffectiveSynth(SYNTH_PLAITS, set) ==
              (plaits ? SYNTH_PLAITS : fallback));
        // A value an older or newer manifest gave: as not playable.
        CHECK(EffectiveSynth(7, set) == fallback);
        // Actions step through the playable synths only.
        for (int v = 0; v < SYNTH_LAST; ++v) {
          const uint8_t next = NextSynth(v, set);
          CHECK(!set || (set & (1 << next)));
        }
      }
    }
  }
  const uint8_t all = SynthMask(true, true, true);
  CHECK(NextSynth(SYNTH_BEADS, all) == SYNTH_PLAITS);
  CHECK(NextSynth(SYNTH_RINGS, all) == SYNTH_BEADS);
  CHECK(NextSynth(SYNTH_BEADS, SynthMask(true, false, true)) == SYNTH_RINGS);
}

int main() {
  // Errors reach the log even if a sanitizer stops the program after them.
  setvbuf(stdout, NULL, _IONBF, 0);
  TestSizes();
  TestZeroedRam();
  TestConfigure();
  TestControlMapping();
  TestFullDamping();
  TestStrumPrecedence();
  TestRingsPitchStep();
  TestRingsReentryStrum();
  TestRingsStrumRetunesVoice();
  TestRingsPitchScaleRange();
  TestRingsStepBelowRange();
  TestRingsPelogStep();
  TestRingsStepAfterRandom();
  TestRingsStepAcrossLimit();
  TestRingsStepStrumsNextBlock();
  TestRingsStrumCommitsOnce();
  TestRingsIgnoresRandomSteps();
  TestRingsSilentTop();
  TestPitchBound();
  TestRingsSynthApp();
  TestRingsPitchHysteresis();
  TestRingsRandomWalk();
  TestRingsControlSmoothing();
  TestRingsEntry();
  TestRingsShapeStep();
  TestRingsRandomPitch();
  TestRingsCvBetweenStrums();
  TestSynthChoice();
  TestReverbFullWetBloom();
  return test_checker.failures() ? 1 : 0;
}
