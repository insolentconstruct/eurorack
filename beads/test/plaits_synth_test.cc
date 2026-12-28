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
// Plaits synth: skipped AUX, models, shared 6-op banks, voice allocation,
// model detents and RAM bounds.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "stmlib/utils/random.h"

#include "beads/test/test_checker.h"

#define private public
#include "beads/dsp/plaits_synth.h"
#include "plaits/dsp/speech/lpc_speech_synth_controller.h"
#include "plaits/dsp/speech/lpc_speech_synth_words.h"
#undef private
#include "stmlib/utils/buffer_allocator.h"

#include "beads/test/plaits_aux.h"
#include "beads/test/plaits_fm_banks.h"

using namespace beads;

// GCC 12 to 14 on amd64 and arm64, -ffp-contract=off. Notes from a regular
// SEED pulse train.
const uint32_t kNoteHashes[kNumPlaitsModels] = {
  0x2a2d2972, 0x877170b5, 0xc08556f5, 0x8a883e64,
  0x7707b2a5, 0x707f8c2a, 0xbbaf2a21, 0x2c51fa9c,
  0x64f3cb53, 0x2f58cfb9, 0x394b366a, 0xa9f0b3f3,
  0xc2099a1b, 0x9736e943, 0x0e7b8cbe, 0x2109bc86,
  0x3a9917f1, 0xbc92403f, 0x9500f71a, 0x71f98e78,
  0x1bc184c0, 0xe38220f5, 0x773a4f5a, 0xd80154f8
};

const size_t kBlockSize = 12;
const size_t kGuardSize = 4096;
const uint8_t kGuard = 0xa5;

static PlaitsSynth synth;
static uint16_t reverb_buffer[32768];
static double ram[(kPlaitsSynthRamSize + kGuardSize) / sizeof(double)];

inline uint8_t* Ram() { return reinterpret_cast<uint8_t*>(ram); }

struct Controls {
  Parameters p;
  ModulatedParameter density;
  Processor::MixParameters mix;
  SeedButtonState seed;
  bool freeze;

  Controls() {
    memset(&p, 0, sizeof(p));
    p.time.base = p.size.base = p.shape.base = 0.5f;
    density.base = 0.5f;
    density.cv = 0.0f;
    mix.feedback = 0.0f;
    mix.dry_wet = 0.5f;
    mix.reverb_amount = 0.3f;
    mix.output_gate = false;
    seed = SEED_BUTTON_STATE_LOCKED;
    freeze = false;
  }
};

void Reset() {
  memset(static_cast<void*>(&synth), 0, sizeof(synth));
  memset(reverb_buffer, 0, sizeof(reverb_buffer));
  memset(ram, kGuard, sizeof(ram));
  stmlib::Random::Seed(0x12345678);
  synth.Init(reverb_buffer);
  synth.InitVoices(Ram());
}

void Block(const Controls& c, FloatFrame* out) {
  bool freeze[kBlockSize];
  std::fill(&freeze[0], &freeze[kBlockSize], c.freeze);
  synth.Render(c.seed, NULL, freeze, Synth::RESOLUTION_16_BIT, c.density,
      c.p, c.mix, out, kBlockSize);
}

inline uint32_t Fnv(const void* data, size_t size, uint32_t hash) {
  const uint8_t* bytes = static_cast<const uint8_t*>(data);
  while (size--) {
    hash = (hash ^ *bytes++) * 16777619U;
  }
  return hash;
}

// One SEED press: at DENSITY noon it plays one note.
void Play(Controls* c, FloatFrame* out) {
  c->seed = SEED_BUTTON_STATE_OFF;
  Block(*c, out);
  c->seed = SEED_BUTTON_STATE_ON;
  Block(*c, out);
  c->seed = SEED_BUTTON_STATE_OFF;
}

// Banks in Plaits' order: green, red, yellow.
const int kBankFirst[kNumPlaitsBanks] = { 8, 16, 0 };

inline int BankOf(int model) {
  return model >= 16 ? 1 : (model >= 8 ? 0 : 2);
}

// Selects the model's bank and returns FEEDBACK at the model's centre.
inline float ModelCentre(int model) {
  synth.set_bank(BankOf(model));
  return (float(model - kBankFirst[BankOf(model)]) + 0.5f) / kPlaitsBankSize;
}

bool GuardIntact() {
  const uint8_t* guard = Ram() + kPlaitsSynthRamSize;
  for (size_t i = 0; i < kGuardSize; ++i) {
    if (guard[i] != kGuard) {
      return false;
    }
  }
  return true;
}

// Two seconds of one model; returns the hash of the output.
uint32_t RenderModel(int model, double* rms) {
  Reset();
  Controls c;
  c.mix.feedback = ModelCentre(model);
  c.density.base = 0.3f;
  c.p.pitch.attenuverter = 0.3f;
  uint32_t hash = 2166136261U;
  double energy = 0.0;
  bool finite = true;
  const int kBlocks = 8000;
  for (int block = 0; block < kBlocks; ++block) {
    FloatFrame out[kBlockSize];
    Block(c, out);
    for (size_t i = 0; i < kBlockSize; ++i) {
      finite = finite && std::isfinite(out[i].l) && std::isfinite(out[i].r) &&
          fabsf(out[i].l) < 4.0f && fabsf(out[i].r) < 4.0f;
      energy += out[i].l * out[i].l + out[i].r * out[i].r;
    }
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(out);
    for (size_t i = 0; i < sizeof(out); ++i) {
      hash = (hash ^ bytes[i]) * 16777619U;
    }
  }
  CHECK(finite);
  // Notes reach every voice.
  for (int v = 0; v < kNumPlaitsVoices; ++v) {
    CHECK(synth.voice_[v].model() == model);
  }
  *rms = sqrt(energy / double(2 * kBlocks * kBlockSize));
  return hash;
}

void TestEveryModelRenders() {
  test_checker.Start("TestEveryModelRenders");
  for (int model = 0; model < kNumPlaitsModels; ++model) {
    double rms = 0.0;
    double repeat_rms = 0.0;
    const uint32_t hash = RenderModel(model, &rms);
    CHECK(hash == RenderModel(model, &repeat_rms));
    CHECK(GuardIntact());
    printf("Notes model %2d rms %.4f %08x\n", model, rms, hash);
    CHECK(rms > 0.001);
    CHECK(hash == kNoteHashes[model]);
  }
}

// Every model, resolution and control corner stays finite and converts
// quantizer values in range, checked by float-cast-overflow sanitization.
void TestQuantizationBounds() {
  test_checker.Start("TestQuantizationBounds");
  CHECK(reinterpret_cast<uintptr_t>(Ram()) % kPlaitsRamAlignment == 0);
  for (int model = 0; model < kNumPlaitsModels; ++model) {
    for (int r = 0; r < 4; ++r) {
      for (int corner = 0; corner < 8; ++corner) {
        for (int high = 0; high < 2; ++high) {
          Reset();
          Controls c;
          c.mix.feedback = ModelCentre(model);
          c.density.base = 0.2f;
          // PITCH's +/-24 plus the CV's +/-60 semitones.
          c.p.pitch.base = high ? 84.0f : -84.0f;
          c.p.time.base = (corner & 1) ? 1.0f : 0.0f;
          c.p.size.base = (corner & 2) ? 1.0f : 0.0f;
          c.p.shape.base = (corner & 4) ? 1.0f : 0.0f;
          bool finite = true;
          for (int block = 0; block < 250; ++block) {
            bool freeze[kBlockSize];
            std::fill(&freeze[0], &freeze[kBlockSize], false);
            FloatFrame out[kBlockSize];
            synth.Render(c.seed, NULL, freeze, Synth::Resolution(r),
                c.density, c.p, c.mix, out, kBlockSize);
            for (size_t i = 0; i < kBlockSize; ++i) {
              finite = finite && std::isfinite(out[i].l) &&
                  std::isfinite(out[i].r);
            }
          }
          CHECK(finite);
        }
      }
    }
  }
}

// The 6-op banks follow the voices and Speech's banks, unpacked once and
// shared by all voices.
void TestFmBanksShared() {
  test_checker.Start("TestFmBanksShared");
  Reset();
  const plaits::fm::Patch* banks = reinterpret_cast<const plaits::fm::Patch*>(
      Ram() + kNumPlaitsVoices * kPlaitsVoiceRamSize + kPlaitsSpeechRamSize);
  for (int v = 0; v < kNumPlaitsVoices; ++v) {
    CHECK(synth.voice_[v].fm_banks_ == banks);
  }
  CHECK(FmBanksUnpacked(banks));
}

// Every 6-op patch and bank on all six voices, and another model every fourth
// note. Earlier notes follow TIME, so they change patch too.
const uint32_t kFmBankSwitchHash = 0xb8f6d791;

void TestFmBankSwitches() {
  test_checker.Start("TestFmBankSwitches");
  Reset();
  Controls c;
  c.mix.reverb_amount = 0.0f;
  uint32_t hash = 2166136261U;
  // 96 6-op notes, 32 per bank, and 32 others.
  for (int i = 0; i < 128; ++i) {
    const int fm_note = i - i / 4;
    const int model = i % 4 == 3 ? 9 : 2 + fm_note % kNumPlaitsFmBanks;
    const int patch = (fm_note / kNumPlaitsFmBanks * 13) % kPlaitsFmBankSize;
    c.mix.feedback = ModelCentre(model);
    c.p.time.base = float(patch) / (kPlaitsFmBankSize * 1.02f);
    c.p.pitch.base = float(i % 12);
    for (int block = 0; block < 40; ++block) {
      c.seed = block == 0 ? SEED_BUTTON_STATE_ON : SEED_BUTTON_STATE_OFF;
      FloatFrame out[kBlockSize];
      Block(c, out);
      const uint8_t* bytes = reinterpret_cast<const uint8_t*>(out);
      for (size_t j = 0; j < sizeof(out); ++j) {
        hash = (hash ^ bytes[j]) * 16777619U;
      }
    }
    CHECK(synth.voice_[synth.active_voice_].model() == model);
  }
  CHECK(GuardIntact());
  printf("FM bank switches %08x\n", hash);
  CHECK(hash == kFmBankSwitchHash);
}

// Beads never plays AUX: with PLAITS_NO_AUX these engines skip its work.
void TestAuxSkipped() {
  test_checker.Start("TestAuxSkipped");
  for (int e = 0; e < kNumAuxSkippingEngines; ++e) {
#ifdef PLAITS_NO_AUX
    CHECK(AuxUntouched(e));
#else
    CHECK(!AuxUntouched(e));
#endif  // PLAITS_NO_AUX
  }
}

// Each trigger starts the next voice, which keeps the model and pitch it
// started with; the seventh note reuses the first voice.
void TestVoiceAllocation() {
  test_checker.Start("TestVoiceAllocation");
  Reset();
  Controls c;
  FloatFrame out[kBlockSize];
  c.seed = SEED_BUTTON_STATE_OFF;
  Block(c, out);
  for (int note = 1; note <= 8; ++note) {
    c.p.pitch.base = float(note);
    c.p.time.base = 0.1f * float(note);
    c.mix.feedback = ModelCentre(note);
    c.seed = SEED_BUTTON_STATE_ON;
    Block(c, out);
    c.seed = SEED_BUTTON_STATE_OFF;
    for (int i = 0; i < 100; ++i) {
      Block(c, out);
    }
    const int voice = note % kNumPlaitsVoices;
    CHECK(synth.active_voice_ == voice);
    CHECK(synth.voice_[voice].model() == note);
    CHECK(synth.patch_[voice].model == note);
    CHECK(fabsf(synth.patch_[voice].note - (kPlaitsRootNote + note)) < 1e-4f);
    CHECK(fabsf(synth.patch_[voice].harmonics - 0.1f * note) < 1e-6f);
    // Earlier voices keep their own notes until reused.
    for (int previous = note - 1; previous > note - kNumPlaitsVoices &&
        previous >= 1; --previous) {
      const int v = previous % kNumPlaitsVoices;
      CHECK(synth.patch_[v].model == previous);
      CHECK(fabsf(synth.patch_[v].note - (kPlaitsRootNote + previous)) < 1e-4f);
    }
  }
}

// DENSITY at noon with SEED unpatched plays nothing, as the granular
// processor: silent from power-on with SEED latched, through the press that
// releases the latch, and after the last note decays.
void TestNoonSilent() {
  test_checker.Start("TestNoonSilent");
  // Every model at the shortest decay, then square-wave chords (7) at the
  // longest, as DRY/WET does not reach their hold.
  for (int run = 0; run <= kNumPlaitsModels; ++run) {
    const int model = run < kNumPlaitsModels ? run : 7;
    Reset();
    Controls c;
    c.mix.feedback = ModelCentre(model);
    c.mix.reverb_amount = 0.0f;
    c.mix.dry_wet = run < kNumPlaitsModels ? 0.0f : 1.0f;
    FloatFrame out[kBlockSize];
    // Power-on, the first press, a note at noon, long after it.
    double energy[4] = { };
    for (int phase = 0; phase < 4; ++phase) {
      int voice = synth.active_voice_;
      // SEED is latched at power-on, so the first press only releases it.
      c.seed = phase == 0 ? SEED_BUTTON_STATE_LOCKED : SEED_BUTTON_STATE_OFF;
      if (phase == 1 || phase == 2) {
        // Held: six-operator FM needs a gate longer than one block.
        c.seed = SEED_BUTTON_STATE_ON;
        voice = (voice + (phase == 2)) % kNumPlaitsVoices;
      }
      for (int block = 0; block < 40000; ++block) {
        if (block == 100 && phase) {
          c.seed = SEED_BUTTON_STATE_OFF;
        }
        Block(c, out);
        if (phase < 2 || (phase == 2 ? block < 400 : block >= 36000)) {
          for (size_t i = 0; i < kBlockSize; ++i) {
            energy[phase] += out[i].l * out[i].l + out[i].r * out[i].r;
          }
        }
      }
      CHECK(synth.active_voice_ == voice);
    }
    printf("Noon model %2d: %.3g, press %.3g, note %.3g, after %.3g\n",
        model, energy[0], energy[1], energy[2], energy[3]);
    CHECK(energy[0] < 1e-6);
    CHECK(energy[1] < 1e-6);
    CHECK(energy[2] > 1e-3);
    // Square-wave chords (7) have no decay once clocked, as on Plaits.
    CHECK(model == 7 ? energy[3] > 1.0 : energy[3] < 1e-4);
  }
}

inline bool Near(float a, float b) {
  return fabsf(a - b) < 1e-5f;
}

// Plays a note and releases SEED. Unlike Play above, no block passes before
// the press, so the previous note does not hear the new PITCH.
void Play(Controls* c) {
  FloatFrame out[kBlockSize];
  c->seed = SEED_BUTTON_STATE_ON;
  Block(*c, out);
  c->seed = SEED_BUTTON_STATE_OFF;
  Block(*c, out);
}

// Blocks until every voice has taken its turn after a move.
void Settle(const Controls& c, FloatFrame* out) {
  for (int i = 0; i < kNumPlaitsVoices; ++i) {
    Block(c, out);
  }
}

// HARMONICS, TIMBRE and MORPH follow knob and CV on every voice (#572).
void TestLiveTimbre() {
  test_checker.Start("TestLiveTimbre");
  Reset();
  Controls c;
  c.density.base = 0.3f;
  c.seed = SEED_BUTTON_STATE_OFF;
  for (int note = 0; note < kNumPlaitsVoices; ++note) {
    Play(&c);
  }
  c.p.time.base = 0.2f;
  c.p.size.base = 0.8f;
  c.p.shape.base = 0.3f;
  c.p.size.has_cv = true;
  c.p.size.attenuverter = 0.5f;
  c.p.size.cv = -0.4f;
  FloatFrame out[kBlockSize];
  Settle(c, out);
  for (int v = 0; v < kNumPlaitsVoices; ++v) {
    CHECK(Near(synth.patch_[v].harmonics, 0.2f));
    CHECK(Near(synth.patch_[v].timbre, 0.6f));
    CHECK(Near(synth.patch_[v].morph, 0.3f));
  }
}

// A move under the threshold while a pass is running is not written.
void TestPassKeepsThreshold() {
  test_checker.Start("TestPassKeepsThreshold");
  Reset();
  Controls c;
  c.density.base = 0.3f;
  c.seed = SEED_BUTTON_STATE_OFF;
  for (int note = 0; note < kNumPlaitsVoices; ++note) {
    Play(&c);
  }
  FloatFrame out[kBlockSize];
  Settle(c, out);
  c.p.size.base = 0.8f;
  Block(c, out);
  c.p.size.base = 0.801f;
  Settle(c, out);
  for (int v = 0; v < kNumPlaitsVoices; ++v) {
    CHECK(fabsf(synth.patch_[v].timbre - 0.8f) < 0.0001f);
  }
}

// A note starts on the values a running pass writes, so the pass changes
// nothing in it, whether or not a later note has started since.
void TestNoteKeepsItsSettings() {
  test_checker.Start("TestNoteKeepsItsSettings");
  // Every place of the notes in the pass, at every point of the pass.
  for (int step = 0; step < kNumPlaitsVoices * kNumPlaitsVoices; ++step) {
    const int start = 1 + step / kNumPlaitsVoices;
    Reset();
    Controls c;
    c.density.base = 0.3f;
    c.seed = SEED_BUTTON_STATE_OFF;
    const int notes = kNumPlaitsVoices + step % kNumPlaitsVoices;
    for (int note = 0; note < notes; ++note) {
      Play(&c);
    }
    FloatFrame out[kBlockSize];
    Settle(c, out);
    c.p.size.base = 0.8f;
    for (int block = 0; block < start; ++block) {
      Block(c, out);
    }
    c.p.size.base = 0.801f;
    Play(&c);
    const int first = synth.active_voice_;
    const float first_timbre = synth.patch_[first].timbre;
    Play(&c);
    const int second = synth.active_voice_;
    const float second_timbre = synth.patch_[second].timbre;
    for (int block = 0; block < kNumPlaitsVoices; ++block) {
      Block(c, out);
      CHECK(synth.patch_[first].timbre == first_timbre);
      CHECK(synth.patch_[second].timbre == second_timbre);
    }
  }
}

// The newest voice follows at once and the others one a block, only once a
// control has moved past the noise threshold.
void TestOlderVoicesTakeTurns() {
  test_checker.Start("TestOlderVoicesTakeTurns");
  Reset();
  Controls c;
  c.density.base = 0.3f;
  c.seed = SEED_BUTTON_STATE_OFF;
  for (int note = 0; note < kNumPlaitsVoices; ++note) {
    Play(&c);
  }
  FloatFrame out[kBlockSize];
  Settle(c, out);
  c.p.size.base = 0.8f;
  for (int block = 1; block <= kNumPlaitsVoices; ++block) {
    Block(c, out);
    int followed = 0;
    for (int v = 0; v < kNumPlaitsVoices; ++v) {
      followed += Near(synth.patch_[v].timbre, 0.8f);
    }
    CHECK(Near(synth.patch_[synth.active_voice_].timbre, 0.8f));
    CHECK(followed >= block);
    CHECK(followed <= block + 1);
  }
  // Below the threshold nothing is written, the newest voice included.
  const int older = (synth.active_voice_ + 1) % kNumPlaitsVoices;
  const int newest = synth.active_voice_;
  synth.patch_[newest].timbre = 0.4f;
  Block(c, out);
  CHECK(Near(synth.patch_[newest].timbre, 0.4f));
  synth.patch_[newest].timbre = 0.8f;
  c.p.size.base = 0.801f;
  Settle(c, out);
  CHECK(Near(synth.patch_[older].timbre, 0.8f));
  CHECK(Near(synth.patch_[synth.active_voice_].timbre, 0.8f));
  c.p.size.base = 0.81f;
  Settle(c, out);
  CHECK(Near(synth.patch_[older].timbre, 0.81f));
  // A sweep slower than the threshold still arrives: it is measured from the
  // last value followed.
  for (int step = 1; step <= 180; ++step) {
    c.p.size.base = 0.81f + 0.0005f * step;
    Block(c, out);
  }
  Settle(c, out);
  for (int v = 0; v < kNumPlaitsVoices; ++v) {
    CHECK(fabsf(synth.patch_[v].timbre - 0.9f) <= 0.0026f);
  }
}

// An older note of a costly model holds its controls; the
// newest follows, and so do older notes of other models.
void TestHeldModels() {
  test_checker.Start("TestHeldModels");
  for (int model = 0; model < 100; ++model) {
    CHECK(PlaitsSynth::HoldsWhenOlder(model) ==
        (model == 14 || model == 70 || model == 91 || model == 93 ||
         model == 94 || model == 95));
  }
  Reset();
  Controls c;
  c.density.base = 0.3f;
  c.seed = SEED_BUTTON_STATE_OFF;
  for (int note = 0; note < kNumPlaitsVoices; ++note) {
    Play(&c);
  }
  FloatFrame out[kBlockSize];
  Settle(c, out);
  const int newest = synth.active_voice_;
  const int held = (newest + 1) % kNumPlaitsVoices;
  const int other = (newest + 2) % kNumPlaitsVoices;
  synth.patch_[held].model = 14;
  synth.patch_[newest].model = 14;
  c.p.time.base = c.p.size.base = c.p.shape.base = 0.8f;
  Settle(c, out);
  CHECK(Near(synth.patch_[held].harmonics, 0.5f));
  CHECK(Near(synth.patch_[held].timbre, 0.5f));
  CHECK(Near(synth.patch_[held].morph, 0.5f));
  CHECK(Near(synth.patch_[newest].timbre, 0.8f));
  CHECK(Near(synth.patch_[other].timbre, 0.8f));
}

// Each note keeps its own random offsets while the knobs move.
void TestNoteSpread() {
  test_checker.Start("TestNoteSpread");
  Reset();
  Controls c;
  c.density.base = 0.3f;
  c.seed = SEED_BUTTON_STATE_OFF;
  c.p.size.attenuverter = 0.2f;
  c.p.pitch.attenuverter = 0.3f;
  float timbre[kNumPlaitsVoices];
  float note[kNumPlaitsVoices];
  for (int i = 0; i < kNumPlaitsVoices; ++i) {
    Play(&c);
    timbre[synth.active_voice_] = synth.patch_[synth.active_voice_].timbre;
    note[synth.active_voice_] = synth.patch_[synth.active_voice_].note;
  }
  // Noon plus up to a fifth of the way to a random value.
  float low = 1.0f;
  float high = 0.0f;
  for (int v = 0; v < kNumPlaitsVoices; ++v) {
    CHECK(fabsf(timbre[v] - 0.5f) <= 0.1f);
    low = std::min(low, timbre[v]);
    high = std::max(high, timbre[v]);
  }
  CHECK(high - low > 0.02f);
  c.p.size.base = 0.7f;
  c.p.pitch.base = 3.0f;
  FloatFrame out[kBlockSize];
  Settle(c, out);
  for (int v = 0; v < kNumPlaitsVoices; ++v) {
    CHECK(Near(synth.patch_[v].timbre - timbre[v], 0.2f));
    CHECK(Near(synth.patch_[v].note - note[v],
        v == synth.active_voice_ ? 3.0f : 0.0f));
  }
}

// The newest note follows PITCH and its CV, on the scale; earlier notes keep
// their pitch.
void TestNewestFollowsPitch() {
  test_checker.Start("TestNewestFollowsPitch");
  Reset();
  Controls c;
  c.density.base = 0.3f;
  c.seed = SEED_BUTTON_STATE_OFF;
  c.p.pitch.base = 2.0f;
  Play(&c);
  const int first = synth.active_voice_;
  c.p.pitch.base = 7.0f;
  Play(&c);
  const int second = synth.active_voice_;
  CHECK(first != second);
  CHECK(Near(synth.patch_[first].note, kPlaitsRootNote + 2.0f));
  CHECK(Near(synth.patch_[second].note, kPlaitsRootNote + 7.0f));
  c.p.pitch.has_cv = true;
  c.p.pitch.cv = 0.5f;
  FloatFrame out[kBlockSize];
  Block(c, out);
  CHECK(Near(synth.patch_[first].note, kPlaitsRootNote + 2.0f));
  CHECK(Near(synth.patch_[second].note, kPlaitsRootNote + 7.5f));
  synth.set_pitch_scale(PITCH_SCALE_CHROMATIC);
  c.p.pitch.cv = 2.2f;
  Block(c, out);
  CHECK(Near(synth.patch_[second].note, kPlaitsRootNote + 9.0f));
  synth.set_pitch_scale(PITCH_SCALE_OFF);
  // A note of a model that cannot be retuned keeps its pitch; another model
  // follows.
  for (int model = 0; model < 100; ++model) {
    CHECK(PlaitsSynth::LatchesPitch(model) == (model == 31 || model == 34 ||
        model == 49 ||
        model == 60 || model == 69 ||
        model == 75 || model == 84 || model == 85));
  }
  synth.patch_[second].model = 69;
  c.p.pitch.base = 3.0f;
  synth.UpdatePatches(c.p, false);
  CHECK(Near(synth.patch_[second].note, kPlaitsRootNote + 9.0f));
  synth.patch_[second].model = 84;
  c.p.pitch.base = 1.0f;
  synth.UpdatePatches(c.p, false);
  CHECK(Near(synth.patch_[second].note, kPlaitsRootNote + 9.0f));
  // Wave Scan keeps SIZE too; an older note of another model follows it.
  for (int model = 0; model < 100; ++model) {
    CHECK(PlaitsSynth::LatchesTimbre(model) == (model == 67));
  }
  synth.patch_[second].model = 67;
  const float held = synth.patch_[second].timbre;
  c.p.size.base = held < 0.5f ? 0.9f : 0.1f;
  synth.UpdatePatches(c.p, false);
  CHECK(synth.patch_[second].timbre == held);
  synth.patch_[second].model = 0;
  synth.UpdatePatches(c.p, false);
  CHECK(!Near(synth.patch_[second].note, kPlaitsRootNote + 9.0f));
}

// The knobs reach the sound of a held note: SIZE moved on a frozen one.
void TestSustainedNoteHearsSize() {
  test_checker.Start("TestSustainedNoteHearsSize");
  uint32_t hash[2];
  for (int moved = 0; moved < 2; ++moved) {
    Reset();
    Controls c;
    c.mix.feedback = ModelCentre(8);
    c.mix.reverb_amount = 0.0f;
    c.density.base = 0.3f;
    c.seed = SEED_BUTTON_STATE_OFF;
    Play(&c);
    c.freeze = true;
    c.p.size.base = moved ? 0.9f : 0.5f;
    hash[moved] = 2166136261U;
    for (int block = 0; block < 1000; ++block) {
      FloatFrame out[kBlockSize];
      Block(c, out);
      hash[moved] = Fnv(out, sizeof(out), hash[moved]);
    }
  }
  CHECK(hash[0] != hash[1]);
}

// Six frozen notes of model, TIME swept over its range or left alone, then
// the hash of what they play.
uint32_t HeldNotes(int model, bool sweep) {
  Reset();
  Controls c;
  c.mix.feedback = ModelCentre(model);
  c.mix.reverb_amount = 0.0f;
  c.density.base = 0.3f;
  c.seed = SEED_BUTTON_STATE_OFF;
  c.p.time.base = 0.8f;
  for (int i = 0; i < kNumPlaitsVoices; ++i) {
    Play(&c);
  }
  c.freeze = true;
  uint32_t hash = 2166136261U;
  for (int block = 0; block < 2000; ++block) {
    if (sweep) {
      c.p.time.base = float(block % 500) / 499.0f;
    }
    FloatFrame out[kBlockSize];
    Block(c, out);
    hash = Fnv(out, sizeof(out), hash);
  }
  return hash;
}

// A sounding Speech, LPC Words or Shakers note keeps its TIME (HARMONICS): a new
// one would cut off the word, or clear the ringing instrument.
void TestSpeechKeepsHarmonics() {
  test_checker.Start("TestSpeechKeepsHarmonics");
  // Speech Sounds (98) has no words to cut off, so it follows TIME.
  for (int model = 0; model < 100; ++model) {
    CHECK(PlaitsSynth::LatchesHarmonics(model) ==
        (model == 15 || model == 84 || model == 99));
  }
  CHECK(HeldNotes(15, false) == HeldNotes(15, true));
  // The control: another model hears the sweep.
  CHECK(HeldNotes(8, false) != HeldNotes(8, true));

  // The next note takes TIME.
  Reset();
  Controls c;
  c.mix.feedback = ModelCentre(15);
  c.density.base = 0.3f;
  c.seed = SEED_BUTTON_STATE_OFF;
  c.p.time.base = 0.8f;
  Play(&c);
  const int first = synth.active_voice_;
  c.p.time.base = 0.1f;
  Play(&c);
  CHECK(Near(synth.patch_[first].harmonics, 0.8f));
  CHECK(Near(synth.patch_[synth.active_voice_].harmonics, 0.1f));
}

// As on Plaits, a triggered 6-op note keeps the patch TIME picked; the next
// trigger picks again.
void TestFmPatchSetAtTrigger() {
  test_checker.Start("TestFmPatchSetAtTrigger");
  CHECK(HeldNotes(2, false) == HeldNotes(2, true));
  uint32_t hash[2];
  for (int moved = 0; moved < 2; ++moved) {
    Reset();
    Controls c;
    c.mix.feedback = ModelCentre(2);
    c.mix.reverb_amount = 0.0f;
    c.density.base = 0.3f;
    c.seed = SEED_BUTTON_STATE_OFF;
    c.p.time.base = moved ? 0.2f : 0.8f;
    hash[moved] = 2166136261U;
    Play(&c);
    for (int block = 0; block < 200; ++block) {
      FloatFrame out[kBlockSize];
      Block(c, out);
      hash[moved] = Fnv(out, sizeof(out), hash[moved]);
    }
  }
  CHECK(hash[0] != hash[1]);
}

// Six frozen Chiptune notes, then a seventh. After the six, TIME (moved 1) or
// SIZE (moved 2) goes elsewhere. Hashes what plays before and after the
// seventh.
void ChiptuneNotes(int moved, uint32_t* held, uint32_t* next) {
  Reset();
  Controls c;
  c.mix.feedback = ModelCentre(7);
  c.mix.reverb_amount = 0.0f;
  c.density.base = 0.3f;
  c.seed = SEED_BUTTON_STATE_OFF;
  c.p.time.base = 0.2f;
  c.p.size.base = 0.2f;
  for (int i = 0; i < kNumPlaitsVoices; ++i) {
    Play(&c);
  }
  c.freeze = true;
  if (moved == 1) {
    c.p.time.base = 0.8f;
  } else if (moved == 2) {
    // Arpeggio down instead of up, so the second note differs.
    c.p.size.base = 0.45f;
  }
  uint32_t* hash[2] = { held, next };
  for (int part = 0; part < 2; ++part) {
    if (part) {
      Play(&c);
    }
    *hash[part] = 2166136261U;
    for (int block = 0; block < 500; ++block) {
      FloatFrame out[kBlockSize];
      Block(c, out);
      *hash[part] = Fnv(out, sizeof(out), *hash[part]);
    }
  }
}

// As on Plaits, triggered Chiptune notes keep the chord (TIME) and arpeggio
// pattern (SIZE) of their rising edge; the next trigger takes the new ones.
void TestChiptuneSetAtTrigger() {
  test_checker.Start("TestChiptuneSetAtTrigger");
  uint32_t held, next;
  ChiptuneNotes(0, &held, &next);
  for (int moved = 1; moved <= 2; ++moved) {
    uint32_t moved_held, moved_next;
    ChiptuneNotes(moved, &moved_held, &moved_next);
    CHECK(moved_held == held);
    CHECK(moved_next != next);
  }
}

// SIZE of every voice after six notes started at `start` and moved to noon,
// with CV adding a random amount to it.
void RandomSize(float start, float* timbre) {
  Reset();
  Controls c;
  c.density.base = 0.3f;
  c.seed = SEED_BUTTON_STATE_OFF;
  c.p.size.base = start;
  c.p.size.has_cv = true;
  c.p.size.attenuverter = -0.4f;
  c.p.size.cv = 1.0f;
  for (int i = 0; i < kNumPlaitsVoices; ++i) {
    Play(&c);
  }
  c.p.size.base = 0.5f;
  FloatFrame out[kBlockSize];
  Settle(c, out);
  for (int v = 0; v < kNumPlaitsVoices; ++v) {
    timbre[v] = synth.patch_[v].timbre;
  }
}

// Clipping when a note starts leaves its draw whole.
void TestClippedDrawKept() {
  test_checker.Start("TestClippedDrawKept");
  float clipped[kNumPlaitsVoices];
  float reference[kNumPlaitsVoices];
  RandomSize(1.0f, clipped);
  RandomSize(0.5f, reference);
  float high = 0.0f;
  for (int v = 0; v < kNumPlaitsVoices; ++v) {
    CHECK(Near(clipped[v], reference[v]));
    high = std::max(high, reference[v]);
  }
  // Some draw was positive, so it clipped at the top.
  CHECK(high > 0.52f);
}

// FEEDBACK picks one of eight models per bank (#190): green 8-15 at power-on,
// red 16-23, yellow 0-7; ends stay in the bank and a step keeps the detent.
void TestBankDetents() {
  test_checker.Start("TestBankDetents");
  Reset();
  CHECK(synth.first_model_ == 8);
  Controls c;
  FloatFrame out[kBlockSize];
  const int kSteps = 8000;
  for (int pass = 0; pass < 2; ++pass) {
    for (int bank = 0; bank < kNumPlaitsBanks; ++bank) {
      const int first = kBankFirst[bank];
      // Switch at either end of the knob from the previous bank.
      const int previous = (bank + kNumPlaitsBanks - 1) % kNumPlaitsBanks;
      for (int end = 0; end < 2; ++end) {
        synth.set_bank(previous);
        c.mix.feedback = end ? 1.0f : 0.0f;
        Block(c, out);
        synth.set_bank(bank);
        Play(&c, out);
        CHECK(synth.patch_[synth.active_voice_].model ==
            first + (end ? kPlaitsBankSize - 1 : 0));
      }
      int model = first + kPlaitsBankSize - 1;
      int steps = 0;
      for (int i = kSteps; i >= 0; --i) {
        c.mix.feedback = float(i) / kSteps;
        Play(&c, out);
        const int selected = first + synth.model_quantizer_.quantized_value();
        if (selected != model) {
          CHECK(selected == model - 1);
          model = selected;
          ++steps;
        }
        CHECK(synth.patch_[synth.active_voice_].model == model);
      }
      CHECK(model == first && steps == kPlaitsBankSize - 1);
      for (int i = 0; i <= kSteps; ++i) {
        c.mix.feedback = float(i) / kSteps;
        Block(c, out);
        const int selected = first + synth.model_quantizer_.quantized_value();
        if (selected != model) {
          // Eight equal detents; steps up one hysteresis late.
          CHECK(selected == model + 1);
          const float position = (selected - first + 0.048f) / 8.0f;
          CHECK(fabsf(c.mix.feedback - position) < 0.0005f);
          model = selected;
        }
      }
      CHECK(model == first + kPlaitsBankSize - 1);
    }
  }
  // Notes keep the model they started with when the bank changes.
  Reset();
  synth.set_bank(1);
  c.mix.feedback = 1.0f;
  c.seed = SEED_BUTTON_STATE_ON;
  Block(c, out);
  const int voice = synth.active_voice_;
  CHECK(synth.patch_[voice].model == 23);
  c.seed = SEED_BUTTON_STATE_OFF;
  synth.set_bank(2);
  Block(c, out);
  CHECK(synth.patch_[voice].model == 23);
  // Inside the hysteresis band, a bank change keeps the detent.
  for (int bank = 0; bank < kNumPlaitsBanks; ++bank) {
    synth.set_bank(0);
    c.mix.feedback = 0.4f;
    Block(c, out);
    c.mix.feedback = 2.98f / 8.0f;
    Block(c, out);
    CHECK(synth.model_quantizer_.quantized_value() == 3);
    synth.set_bank(bank);
    c.seed = SEED_BUTTON_STATE_ON;
    Block(c, out);
    c.seed = SEED_BUTTON_STATE_OFF;
    CHECK(synth.patch_[synth.active_voice_].model == kBankFirst[bank] + 3);
  }
  // Noon is the edge between the fourth and fifth models: each bank step
  // keeps the side the knob came from, with no jump to another model.
  for (int from_above = 0; from_above < 2; ++from_above) {
    synth.set_bank(0);
    c.mix.feedback = from_above ? 0.6f : 0.4f;
    Block(c, out);
    c.mix.feedback = 0.5f;
    for (int step = 0; step <= kNumPlaitsBanks; ++step) {
      const int bank = step % kNumPlaitsBanks;
      synth.set_bank(bank);
      for (int i = 0; i < 4; ++i) {
        c.seed = i == 0 ? SEED_BUTTON_STATE_ON : SEED_BUTTON_STATE_OFF;
        Block(c, out);
        CHECK(synth.patch_[synth.active_voice_].model ==
            kBankFirst[bank] + 3 + from_above);
      }
    }
  }
}

// FREEZE holds a ringing note at its level instead of letting it decay.
void TestFreezeSustains() {
  test_checker.Start("TestFreezeSustains");
  double level[2];
  for (int freeze = 0; freeze < 2; ++freeze) {
    Reset();
    Controls c;
    c.mix.feedback = ModelCentre(8);  // Virtual analog, through the LPG.
    c.mix.reverb_amount = 0.0f;
    c.mix.dry_wet = 0.2f;
    FloatFrame out[kBlockSize];
    c.seed = SEED_BUTTON_STATE_ON;
    Block(c, out);
    c.seed = SEED_BUTTON_STATE_OFF;
    for (int i = 0; i < 40; ++i) {
      Block(c, out);
    }
    c.freeze = freeze;
    double energy = 0.0;
    for (int i = 0; i < 8000; ++i) {
      Block(c, out);
      if (i >= 7000) {
        for (size_t j = 0; j < kBlockSize; ++j) {
          energy += out[j].l * out[j].l;
        }
      }
    }
    level[freeze] = energy;
  }
  printf("Freeze off %.3g, on %.3g\n", level[0], level[1]);
  CHECK(level[0] < 1e-6);
  CHECK(level[1] > 1.0);

  // FREEZE held from the first block, before any note: voices that never
  // played stay silent.
  Reset();
  Controls c;
  c.mix.feedback = ModelCentre(8);
  c.mix.reverb_amount = 0.0f;
  c.seed = SEED_BUTTON_STATE_OFF;
  c.density.base = 0.3f;
  c.freeze = true;
  double energy = 0.0;
  for (int i = 0; i < 2000; ++i) {
    FloatFrame out[kBlockSize];
    Block(c, out);
    for (size_t j = 0; j < kBlockSize; ++j) {
      energy += out[j].l * out[j].l + out[j].r * out[j].r;
    }
  }
  printf("Freeze from start %.3g\n", energy);
  CHECK(energy < 1e-6);
}

// Speech word banks as Mutable Instruments' synchronous Load decodes them:
// frames, words, FNV-1a of the frames and word boundaries; then the blocks
// the sliced load takes.
const int kWordBankFrames[LPC_SPEECH_SYNTH_NUM_WORD_BANKS] = {
  229, 229, 524, 604, 926
};
const int kWordBankWords[LPC_SPEECH_SYNTH_NUM_WORD_BANKS] = {
  7, 11, 26, 26, 22
};
const uint32_t kWordBankHashes[LPC_SPEECH_SYNTH_NUM_WORD_BANKS] = {
  0x4b953df5, 0xe4c9acc0, 0x762895c2, 0x77b80f2c, 0x1a990b17
};
const int kWordBankLoadBlocks[LPC_SPEECH_SYNTH_NUM_WORD_BANKS] = {
  8, 8, 17, 19, 29
};
// The word that follows a bank change from bank (b + 1) % 5 to bank b, as
// Mutable Instruments' controller plays it with the change and its trigger
// kWordBankLoadBlocks[b] - 1 blocks later (GCC 12, -ffp-contract=off).
const uint32_t kWordBankChangeHashes[LPC_SPEECH_SYNTH_NUM_WORD_BANKS] = {
  0x11ad03a2, 0xbf169bf8, 0x3a7753d9, 0x3b593c26, 0xf5f71ca8
};

static uint8_t speech_ram[16384];
static plaits::LPCSpeechSynthWordBank word_bank;
static plaits::LPCSpeechSynthController speech;

void ResetSpeech() {
  memset(speech_ram, 0, sizeof(speech_ram));
  stmlib::Random::Seed(0x12345678);
  stmlib::BufferAllocator allocator(speech_ram, sizeof(speech_ram));
  word_bank.Init(plaits::word_banks_, LPC_SPEECH_SYNTH_NUM_WORD_BANKS,
      &allocator);
  speech.Init(&word_bank);
}

// Loads a bank as the controller does, one call per block; returns the calls.
int LoadWordBank(int bank) {
  int calls = 0;
  do {
    const int before = word_bank.loading_bank_ == bank
        ? word_bank.num_frames() : 0;
    const bool was_loading = word_bank.loaded_bank_ != bank;
    const bool loaded = word_bank.Load(bank);
    ++calls;
    CHECK(word_bank.num_frames() - before <=
        plaits::kLPCSpeechSynthFramesPerLoad);
    // True once, from the call that completes the bank.
    CHECK(loaded == (was_loading && !word_bank.loading()));
  } while (word_bank.loading() && calls < 100);
  return calls;
}

bool WordBankIs(int bank) {
  const uint32_t hash = Fnv(word_bank.frames_,
      word_bank.num_frames_ * sizeof(plaits::LPCSpeechSynth::Frame),
      2166136261U);
  return !word_bank.loading() && word_bank.loaded_bank_ == bank &&
      word_bank.num_frames_ == kWordBankFrames[bank] &&
      word_bank.num_words_ == kWordBankWords[bank] &&
      Fnv(word_bank.word_boundaries_, (word_bank.num_words_ + 1) * sizeof(int),
          hash) == kWordBankHashes[bank];
}

void TestWordBankLoads() {
  test_checker.Start("TestWordBankLoads");
  for (int b = 0; b < LPC_SPEECH_SYNTH_NUM_WORD_BANKS; ++b) {
    ResetSpeech();
    CHECK(LoadWordBank(b) == kWordBankLoadBlocks[b]);
    CHECK(WordBankIs(b));
    CHECK(!word_bank.Load(b));
    CHECK(WordBankIs(b));
  }
  // A bank change during a load restarts it, even back to the bank that
  // was loaded before.
  for (int a = 0; a < LPC_SPEECH_SYNTH_NUM_WORD_BANKS; ++a) {
    for (int b = 0; b < LPC_SPEECH_SYNTH_NUM_WORD_BANKS; ++b) {
      for (int calls = 1; calls < 4; ++calls) {
        ResetSpeech();
        LoadWordBank(a);
        for (int i = 0; i < calls; ++i) {
          word_bank.Load(b);
        }
        LoadWordBank(a);
        CHECK(WordBankIs(a));
        for (int i = 0; i < calls; ++i) {
          word_bank.Load(b);
        }
        LoadWordBank(b);
        CHECK(WordBankIs(b));
      }
    }
  }
}

// The bit stream's table reverses every byte.
void TestBitReversal() {
  test_checker.Start("TestBitReversal");
  for (int b = 0; b < 256; ++b) {
    int reversed = 0;
    for (int bit = 0; bit < 8; ++bit) {
      reversed |= ((b >> bit) & 1) << (7 - bit);
    }
    CHECK(plaits::BitStream::reverse_lut_[b] == reversed);
  }
}

static uint8_t shared_speech_ram[16384];
static plaits::LPCSpeechSynthWordBank shared_word_bank;

// Loads both word banks one call each, the first decoding as Mutable
// Instruments' Load does, the second copying the synth's decoded banks.
bool LoadSharedStep(int bank) {
  const plaits::LPCSpeechSynthWordBank* decoded =
      plaits::LPCSpeechSynthWordBank::decoded_banks_;
  plaits::LPCSpeechSynthWordBank::set_decoded_banks(NULL);
  const bool loaded = word_bank.Load(bank);
  plaits::LPCSpeechSynthWordBank::set_decoded_banks(decoded);
  const bool shared_loaded = shared_word_bank.Load(bank);
  return loaded == shared_loaded &&
      word_bank.num_frames_ == shared_word_bank.num_frames_ &&
      word_bank.num_words_ == shared_word_bank.num_words_ &&
      word_bank.loaded_bank_ == shared_word_bank.loaded_bank_ &&
      word_bank.loading_bank_ == shared_word_bank.loading_bank_ &&
      !memcmp(speech_ram, shared_speech_ram, sizeof(speech_ram));
}

// Per call, the shared decode leaves each voice's RAM as decoding does.
void TestSharedWordBanks() {
  test_checker.Start("TestSharedWordBanks");
  Reset();
  CHECK(plaits::LPCSpeechSynthWordBank::decoded_banks_ != NULL);
  CHECK(GuardIntact());
  for (int a = 0; a < LPC_SPEECH_SYNTH_NUM_WORD_BANKS; ++a) {
    for (int b = 0; b < LPC_SPEECH_SYNTH_NUM_WORD_BANKS; ++b) {
      for (int calls = 1; calls <= kWordBankLoadBlocks[a]; ++calls) {
        for (int reset = 0; reset < 2; ++reset) {
          ResetSpeech();
          memset(shared_speech_ram, 0, sizeof(shared_speech_ram));
          stmlib::BufferAllocator allocator(
              shared_speech_ram, sizeof(shared_speech_ram));
          shared_word_bank.Init(plaits::word_banks_,
              LPC_SPEECH_SYNTH_NUM_WORD_BANKS, &allocator);
          bool same = true;
          for (int i = 0; i < calls; ++i) {
            same = same && LoadSharedStep(a);
          }
          if (reset) {
            word_bank.Reset();
            shared_word_bank.Reset();
          }
          for (int i = 0; i < 100 && word_bank.loaded_bank_ != b; ++i) {
            same = same && LoadSharedStep(b);
          }
          for (int i = 0; i < 100 && word_bank.loaded_bank_ != a; ++i) {
            same = same && LoadSharedStep(a);
          }
          CHECK(same);
          CHECK(WordBankIs(a));
        }
      }
    }
  }
  CHECK(GuardIntact());
}

// A word that ended on bank (b + 1) % 5, then a bank change to b with a
// trigger: the word plays when the bank is loaded, sample for sample as
// Mutable Instruments' controller plays it with the change made then.
void TestWordBankChangeDelaysWord() {
  test_checker.Start("TestWordBankChangeDelaysWord");
  for (int b = 0; b < LPC_SPEECH_SYNTH_NUM_WORD_BANKS; ++b) {
    const int a = (b + 1) % LPC_SPEECH_SYNTH_NUM_WORD_BANKS;
    ResetSpeech();
    LoadWordBank(a);
    float excitation[kBlockSize];
    float out[kBlockSize];
    const float f0 = 100.0f / 48000.0f;
    for (int i = 0; i < 12000; ++i) {
      speech.Render(false, i == 0, a, f0, 0.3f, 0.5f, 0.0f, 0.5f, 0.8f,
          excitation, out, kBlockSize);
    }
    uint32_t hash = 2166136261U;
    for (int i = 0; i < 8000; ++i) {
      speech.Render(false, i == 0, b, f0, 0.3f, 0.5f, 0.55f, 0.5f, 0.8f,
          excitation, out, kBlockSize);
      hash = Fnv(out, sizeof(out), hash);
      hash = Fnv(excitation, sizeof(excitation), hash);
    }
    CHECK(hash == kWordBankChangeHashes[b]);
  }
  // A waiting word is dropped by a Reset, the phonemes, or both.
  for (int drop = 0; drop < 3; ++drop) {
    const bool phonemes = drop != 0;
    ResetSpeech();
    LoadWordBank(0);
    float excitation[kBlockSize];
    float out[kBlockSize];
    const float f0 = 100.0f / 48000.0f;
    speech.Render(false, true, 4, f0, 0.3f, 0.5f, 0.55f, 0.5f, 0.8f,
        excitation, out, kBlockSize);
    CHECK(word_bank.loading());
    if (drop != 1) {
      word_bank.Reset();
    }
    for (int i = 0; i < 40; ++i) {
      speech.Render(false, false, phonemes ? -1 : 4, f0, 0.3f, 0.5f, 0.55f,
          0.5f, 0.8f, excitation, out, kBlockSize);
    }
    CHECK(speech.playback_frame_ == -1);
    CHECK(speech.remaining_frame_samples_ == 0);
  }
}

// HARMONICS from the last word bank down to the phonemes (#280), mid-word
// and after the word: the word's frame numbers never index the phonemes.
void TestPhonemesAfterWord() {
  test_checker.Start("TestPhonemesAfterWord");
  const int last = LPC_SPEECH_SYNTH_NUM_WORD_BANKS - 1;
  for (int ended = 0; ended < 2; ++ended) {
    ResetSpeech();
    LoadWordBank(last);
    float excitation[kBlockSize];
    float out[kBlockSize];
    const float f0 = 100.0f / 48000.0f;
    const int word_blocks = ended ? 4000 : 100;
    for (int i = 0; i < word_blocks; ++i) {
      speech.Render(false, i == 0, last, f0, 0.3f, 0.5f, 0.99f, 0.5f, 0.8f,
          excitation, out, kBlockSize);
    }
    CHECK(speech.playback_frame_ >= plaits::kLPCSpeechSynthNumPhonemes);
    for (int i = 0; i < 4000; ++i) {
      speech.Render(false, false, -1, f0, 0.3f, 0.5f, 0.99f, 0.5f, 0.8f,
          excitation, out, kBlockSize);
    }
    CHECK(speech.playback_frame_ == -1);
  }
  // A dip to the phonemes that ends within a frame leaves the word playing.
  ResetSpeech();
  LoadWordBank(last);
  float excitation[kBlockSize];
  float out[kBlockSize];
  const float f0 = 100.0f / 48000.0f;
  for (int i = 0; i < 100; ++i) {
    speech.Render(false, i == 0, last, f0, 0.3f, 0.5f, 0.99f, 0.5f, 0.8f,
        excitation, out, kBlockSize);
  }
  while (speech.remaining_frame_samples_ < 2 * kBlockSize) {
    speech.Render(false, false, last, f0, 0.3f, 0.5f, 0.99f, 0.5f, 0.8f,
        excitation, out, kBlockSize);
  }
  const int frame = speech.playback_frame_;
  speech.Render(false, false, -1, f0, 0.3f, 0.5f, 0.99f, 0.5f, 0.8f,
      excitation, out, kBlockSize);
  CHECK(speech.playback_frame_ == frame);
  for (int i = 0; i < 100; ++i) {
    speech.Render(false, false, last, f0, 0.3f, 0.5f, 0.99f, 0.5f, 0.8f,
        excitation, out, kBlockSize);
  }
  CHECK(speech.playback_frame_ > frame);
}

// The last consonant plays alone: its unweighted partner is not read past
// the phoneme table (#452; AddressSanitizer catches the read).
void TestLastConsonant() {
  test_checker.Start("TestLastConsonant");
  ResetSpeech();
  float excitation[kBlockSize];
  float out[kBlockSize];
  const float f0 = 100.0f / 48000.0f;
  // r = (0.9 + 3 x 0.5 + 7 x f0) x 8 = 19: consonant 9, phoneme 14.
  speech.Render(false, true, -1, f0, 0.3f, 0.5f, 0.9f, 0.5f, 0.8f,
      excitation, out, kBlockSize);
  CHECK(speech.playback_frame_ == -1);
  CHECK(speech.last_playback_frame_ == plaits::kLPCSpeechSynthNumPhonemes);
  for (size_t i = 0; i < kBlockSize; ++i) {
    CHECK(std::isfinite(out[i]));
  }
}

// New notes hold their note across a midpoint until 1/16 of a
// step past it; a scale turned off and on again forgets it (#441).
void TestPlaitsScaleReset() {
  test_checker.Start("TestPlaitsScaleReset");
  Reset();
  synth.set_pitch_scale(PITCH_SCALE_CHROMATIC);
  Controls c;
  c.density.base = 0.3f;
  FloatFrame out[kBlockSize];
  // Chromatic, then Off and on again at the same pitch: a fresh note.
  const float pitches[5] = { 0.49f, 0.54f, 0.54f, 0.54f, 0.43f };
  const float notes[5] = { 0.0f, 0.0f, 0.54f, 1.0f, 0.0f };
  for (int i = 0; i < 5; ++i) {
    if (i == 2 || i == 3) {
      ForgetQuantizedNotes();  // As SysTick does when it publishes a scale.
    }
    synth.set_pitch_scale(i == 2 ? PITCH_SCALE_OFF : PITCH_SCALE_CHROMATIC);
    c.p.pitch.base = pitches[i];
    // About 4.6 notes a second at DENSITY 0.3: a second holds several.
    for (int block = 0; block < 4000; ++block) {
      Block(c, out);
    }
    const PlaitsPatch& patch = synth.patch_[synth.active_voice_];
    CHECK(fabsf(patch.note - kPlaitsRootNote - notes[i]) < 1e-4f);
  }
  // Another scale for one block with no note in it also forgets the note.
  synth.set_pitch_scale(PITCH_SCALE_CHROMATIC);
  c.p.pitch.base = 0.49f;
  for (int block = 0; block < 4000; ++block) {
    Block(c, out);
  }
  ForgetQuantizedNotes();
  synth.set_pitch_scale(PITCH_SCALE_MAJOR);
  c.p.pitch.base = 0.54f;
  Block(c, out);
  ForgetQuantizedNotes();
  synth.set_pitch_scale(PITCH_SCALE_CHROMATIC);
  for (int block = 0; block < 4000; ++block) {
    Block(c, out);
  }
  const PlaitsPatch& patch = synth.patch_[synth.active_voice_];
  CHECK(fabsf(patch.note - kPlaitsRootNote - 1.0f) < 1e-4f);
  synth.set_pitch_scale(PITCH_SCALE_OFF);
}

int main() {
  TestPlaitsScaleReset();
  TestLastConsonant();
  TestAuxSkipped();
  TestBitReversal();
  TestFmBanksShared();
  TestFmBankSwitches();
  TestWordBankLoads();
  TestWordBankChangeDelaysWord();
  TestPhonemesAfterWord();
  TestSharedWordBanks();
  TestVoiceAllocation();
  TestLiveTimbre();
  TestOlderVoicesTakeTurns();
  TestPassKeepsThreshold();
  TestNoteKeepsItsSettings();
  TestHeldModels();
  TestNoteSpread();
  TestNewestFollowsPitch();
  TestSustainedNoteHearsSize();
  TestSpeechKeepsHarmonics();
  TestFmPatchSetAtTrigger();
  TestChiptuneSetAtTrigger();
  TestClippedDrawKept();
  TestNoonSilent();
  TestBankDetents();
  TestFreezeSustains();
  TestEveryModelRenders();
  TestQuantizationBounds();
  return test_checker.failures() ? 1 : 0;
}
