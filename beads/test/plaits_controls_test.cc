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
// Which of TIME, SIZE and SHAPE each Plaits model reads while a note sounds:
// the table in beads/build/docs/DETAILS.md.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>

#include "stmlib/utils/random.h"

#include "beads/blob/libraries/speech_library.h"
#include "beads/dsp/plaits_voice.h"
#include "plaits/dsp/speech/lpc_speech_synth_words.h"
#include "beads/blob/models/acid_engine.h"
#include "beads/blob/models/analog_percussion_engine.h"
#include "beads/blob/models/attractor_engine.h"
#include "beads/blob/models/blown_engine.h"
#include "beads/blob/models/bowed_engine.h"
#include "beads/blob/models/brass_engine.h"
#include "beads/blob/models/bubbletime_engine.h"
#include "beads/blob/models/buzz_engine.h"
#include "beads/blob/models/bytebeat_engine.h"
#include "beads/blob/models/chords_supersaw_engine.h"
#include "beads/blob/models/circuit_zaps_engine.h"
#include "beads/blob/models/clap_engine.h"
#include "beads/blob/models/csaw_engine.h"
#include "beads/blob/models/cymbal_engine.h"
#include "beads/blob/models/diatonic_chord_engine.h"
#include "beads/blob/models/digital_modulation_engine.h"
#include "beads/blob/models/dual_sync_engine.h"
#include "beads/blob/models/fluted_engine.h"
#include "beads/blob/models/fold_engine.h"
#include "beads/blob/models/freshets_formant_engine.h"
#include "beads/blob/models/gendy_engine.h"
#include "beads/blob/models/glisson_engine.h"
#include "beads/blob/models/granular_cloud_engine.h"
#include "beads/blob/models/harmonics_engine.h"
#include "beads/blob/models/helix_engine.h"
#include "beads/blob/models/kick_engine.h"
#include "beads/blob/models/lockstep_engine.h"
#include "beads/blob/models/loopback_engine.h"
#include "beads/blob/models/lpc_words_engine.h"
#include "beads/blob/models/metalwork_engine.h"
#include "beads/blob/models/morph_engine.h"
#include "beads/blob/models/natural_speech_engine.h"
#include "beads/blob/models/noise_bank_engine.h"
#include "beads/blob/models/particle_burst_engine.h"
#include "beads/blob/models/phase_flock_engine.h"
#include "beads/blob/models/phase_weave_engine.h"
#include "beads/blob/models/plucked_engine.h"
#include "beads/blob/models/pulsar_engine.h"
#include "beads/blob/models/question_mark_engine.h"
#include "beads/blob/models/raw_fm_engine.h"
#include "beads/blob/models/reed_pipe_engine.h"
#include "beads/blob/models/ring_mod_engine.h"
#include "beads/blob/models/rulefield_engine.h"
#include "beads/blob/models/saw_comb_engine.h"
#include "beads/blob/models/saw_square_engine.h"
#include "beads/blob/models/saw_swarm_engine.h"
#include "beads/blob/models/scale_stack_engine.h"
#include "beads/blob/models/scanned_engine.h"
#include "beads/blob/models/shakers_engine.h"
#include "beads/blob/models/sideband_engine.h"
#include "beads/blob/models/skins_engine.h"
#include "beads/blob/models/snare_engine.h"
#include "beads/blob/models/spectral_spiral_engine.h"
#include "beads/blob/models/speech_sounds_engine.h"
#include "beads/blob/models/struck_bell_engine.h"
#include "beads/blob/models/struck_drum_engine.h"
#include "beads/blob/models/sub_oscillator_engine.h"
#include "beads/blob/models/tapfield_engine.h"
#include "beads/blob/models/toy_engine.h"
#include "beads/blob/models/triple_engine.h"
#include "beads/blob/models/undertow_engine.h"
#include "beads/blob/models/virtual_analog_variant_engine.h"
#include "beads/blob/models/vosim_engine.h"
#include "beads/blob/models/vowel_engine.h"
#include "beads/blob/models/vowel_fof_engine.h"
#include "beads/blob/models/wave_paraphonic_engine.h"
#include "beads/blob/models/wave_scan_engine.h"
#include "beads/blob/models/wavetable_chord_engine.h"
#include "beads/blob/models/wavetable_scale_stack_engine.h"
#include "beads/blob/models/z_filter_engine.h"
#include "beads/blob/models/zxphase48k_engine.h"
#include "beads/blob/models/zxpulse48k_engine.h"
#include "beads/test/scale_voices_stubs.h"
#include "beads/test/test_checker.h"

extern "C" void plaits_blob_import_speech_naive_init(
    const beads::PlaitsBlobLibrary* library, plaits::NaiveSpeechSynth* synth) {
  synth->Init();
}

extern "C" void plaits_blob_import_speech_naive_render(
    const beads::PlaitsBlobLibrary* library, plaits::NaiveSpeechSynth* synth,
    bool click, float frequency, float phoneme, float vocal_register,
    float* temp, float* excitation, float* output, size_t size) {
  synth->Render(click, frequency, phoneme, vocal_register,
      temp, excitation, output, size);
}

extern "C" void plaits_blob_import_speech_sam_init(
    const beads::PlaitsBlobLibrary* library, plaits::SAMSpeechSynth* synth) {
  synth->Init();
}

extern "C" void plaits_blob_import_speech_sam_render(
    const beads::PlaitsBlobLibrary* library, plaits::SAMSpeechSynth* synth,
    bool consonant, float frequency, float vowel, float formant_shift,
    float* excitation, float* output, size_t size) {
  synth->Render(consonant, frequency, vowel, formant_shift,
      excitation, output, size);
}

static plaits::LPCSpeechSynthWordBank
    decoded_banks[LPC_SPEECH_SYNTH_NUM_WORD_BANKS];

extern "C" void plaits_blob_import_speech_word_bank_init(
    const beads::PlaitsBlobLibrary* library,
    plaits::LPCSpeechSynthWordBank* bank,
    stmlib::BufferAllocator* allocator) {
  bank->Init(plaits::word_banks_, LPC_SPEECH_SYNTH_NUM_WORD_BANKS, allocator);
  bank->set_decoded_banks(decoded_banks);
}

extern "C" void plaits_blob_import_speech_word_bank_reset(
    const beads::PlaitsBlobLibrary* library,
    plaits::LPCSpeechSynthWordBank* bank) {
  bank->Reset();
}

namespace {

const size_t kSize = 24;
const int kBlocks = 4000;
// A control moved while the note sounds moves here, about 10 ms in.
const int kMoveBlock = 20;

float ram[65536];
// The imports are linked here, not looked up.
beads::PlaitsBlobLibrary library;

template<typename E>
void Init(E* e, stmlib::BufferAllocator* a) { e->Init(a); }
void Init(plaits::DiatonicChord* e, stmlib::BufferAllocator* a) {
  e->Init(&library, a);
}
void Init(plaits::ScaleStack* e, stmlib::BufferAllocator* a) {
  e->Init(&library, a);
}
void Init(plaits::WavetableChord* e, stmlib::BufferAllocator* a) {
  e->Init(&library, &library, a);
}
void Init(plaits::WavetableScaleStack* e, stmlib::BufferAllocator* a) {
  e->Init(&library, &library, a);
}
void Init(plaits::WaveParaphonic* e, stmlib::BufferAllocator* a) {
  e->Init(plaits::wav_integrated_waves, a);
}
void Init(plaits::SpeechSounds* e, stmlib::BufferAllocator* a) {
  e->Init(&library, a);
}
void Init(plaits::LPCWords* e, stmlib::BufferAllocator* a) {
  e->Init(&library, a);
}

// A Palette model, as its blob builds it: zeroed state, then Init and Reset.
template<typename E>
struct Engine {
  static void Start() {
    static uint8_t state[sizeof(E)] __attribute__((aligned(16)));
    memset(state, 0, sizeof(state));
    memset(ram, 0, sizeof(ram));
    e = new(state) E;
    stmlib::BufferAllocator allocator(ram, sizeof(ram));
    Init(e, &allocator);
    e->Reset();
  }
  static void Render(
      const float* controls, int trigger, float* out, float* aux) {
    plaits::EngineParameters p;
    memset(&p, 0, sizeof(p));
    p.trigger = trigger;
    p.note = 48.0f;
    p.harmonics = controls[0];
    p.timbre = controls[1];
    p.morph = controls[2];
    p.accent = 0.8f;
    bool enveloped = false;
    e->Render(p, out, aux, kSize, &enveloped);
  }
  static E* e;
};
template<typename E> E* Engine<E>::e;

// A stock model (0-23), in the voice the synth plays it with.
template<int model>
struct Stock {
  static void Start() {
    static beads::PlaitsVoice voice_storage;
    static uint8_t voice_ram[beads::kPlaitsVoiceRamSize];
    static uint8_t speech_ram[beads::kPlaitsSpeechRamSize];
    static uint8_t fm_ram[64 * 1024];
    memset(voice_ram, 0, sizeof(voice_ram));
    beads::PlaitsVoice::DecodeSpeechBanks(speech_ram, voice_ram);
    voice = new(&voice_storage) beads::PlaitsVoice;
    voice->Init(voice_ram, beads::PlaitsVoice::UnpackFmBanks(fm_ram));
  }
  static void Render(
      const float* controls, int trigger, float* out, float* aux) {
    beads::PlaitsPatch patch;
    patch.model = model;
    patch.note = 48.0f;
    patch.harmonics = controls[0];
    patch.timbre = controls[1];
    patch.morph = controls[2];
    voice->Render(patch, trigger, false, 0.8f, 7, out, kSize);
    memset(aux, 0, kSize * sizeof(float));
  }
  static beads::PlaitsVoice* voice;
};
template<int model> beads::PlaitsVoice* Stock<model>::voice;

// Two notes, the second half way.
const size_t kRender = kBlocks * 2 * kSize;

// Plays both notes into `render`, with `control` at `value` from block `from`
// and the others, and it until then, at `base`.
template<typename M>
void Notes(float base, int control, float value, int from, float* render) {
  stmlib::Random::Seed(0x21);
  M::Start();
  float controls[3] = { base, base, base };
  for (int block = 0; block < kBlocks; ++block) {
    if (block == from) {
      controls[control] = value;
    }
    const bool trigger = block == 0 || block == kBlocks / 2;
    float* out = &render[block * 2 * kSize];
    M::Render(controls, trigger
        ? plaits::TRIGGER_RISING_EDGE | plaits::TRIGGER_HIGH
        : plaits::TRIGGER_HIGH, out, out + kSize);
  }
}

// Above float rounding and dying tails: Natural Speech reads the new word bank's
// mean while a word plays, which moves the last bits of the same filter, and
// Kick's SHAPE only scales its excitation, spent in the first milliseconds.
// DETAILS.md says "live: attack only"; this probe moves it after the attack.
bool Differs(const float* a, const float* b, size_t size) {
  for (size_t i = 0; i < size; ++i) {
    if (fabsf(a[i] - b[i]) > 1e-4f) {
      return true;
    }
  }
  return false;
}

// L: moving the control changes the sounding note. T: only a later note (read
// on the rising edge). -: no effect. Two settings, as sparse noise or a
// threshold can hide a control at one.
template<typename M>
void Probe(char* result) {
  const float bases[] = { 0.35f, 0.65f };
  const float values[] = { 0.0f, 0.5f, 1.0f };
  for (int control = 0; control < 3; ++control) {
    bool live = false;
    bool heard = false;
    for (int b = 0; b < 2; ++b) {
      static float still[kRender];
      static float moved[kRender];
      Notes<M>(bases[b], 0, bases[b], 0, still);
      for (int i = 0; i < 3; ++i) {
        Notes<M>(bases[b], control, values[i], kMoveBlock, moved);
        live = live || Differs(moved, still, kRender / 2);
        Notes<M>(bases[b], control, values[i], 0, moved);
        heard = heard || Differs(moved, still, kRender);
      }
    }
    result[control] = live ? 'L' : (heard ? 'T' : '-');
  }
  result[3] = 0;
}

struct Model {
  int id;
  void (*probe)(char*);
  // TIME, SIZE and SHAPE.
  const char* reads;
};

const Model kModels[] = {
  { 0, &Probe<Stock<0> >, "LLL" },
  { 1, &Probe<Stock<1> >, "LLL" },
  { 2, &Probe<Stock<2> >, "TLL" },
  { 3, &Probe<Stock<3> >, "TLL" },
  { 4, &Probe<Stock<4> >, "TLL" },
  { 5, &Probe<Stock<5> >, "LLL" },
  { 6, &Probe<Stock<6> >, "LLL" },
  { 7, &Probe<Stock<7> >, "TTL" },
  { 8, &Probe<Stock<8> >, "LLL" },
  { 9, &Probe<Stock<9> >, "LLL" },
  { 10, &Probe<Stock<10> >, "LLL" },
  { 11, &Probe<Stock<11> >, "LLL" },
  { 12, &Probe<Stock<12> >, "LLL" },
  { 13, &Probe<Stock<13> >, "LLL" },
  { 14, &Probe<Stock<14> >, "LLL" },
  { 15, &Probe<Stock<15> >, "LLL" },
  { 16, &Probe<Stock<16> >, "LLL" },
  { 17, &Probe<Stock<17> >, "LLL" },
  { 18, &Probe<Stock<18> >, "LLL" },
  { 19, &Probe<Stock<19> >, "LLL" },
  { 20, &Probe<Stock<20> >, "LLL" },
  { 21, &Probe<Stock<21> >, "LLL" },
  { 22, &Probe<Stock<22> >, "LLL" },
  { 23, &Probe<Stock<23> >, "LLL" },
  { 28, &Probe<Engine<plaits::NaturalSpeech> >, "TLT" },
  { 29, &Probe<Engine<plaits::Glisson> >, "LLL" },
  { 30, &Probe<Engine<plaits::Gendy> >, "LLL" },
  { 31, &Probe<Engine<plaits::Scanned> >, "LLL" },
  { 32, &Probe<Engine<plaits::Pulsar> >, "LLL" },
  { 33, &Probe<Engine<plaits::Loopback> >, "LLL" },
  { 34, &Probe<Engine<plaits::Lockstep> >, "LLL" },
  { 35, &Probe<Engine<plaits::Tapfield> >, "LLL" },
  { 36, &Probe<Engine<plaits::PhaseWeave> >, "LLL" },
  { 37, &Probe<Engine<plaits::Sideband> >, "LLL" },
  { 38, &Probe<Engine<plaits::Attractor> >, "LLL" },
  { 39, &Probe<Engine<plaits::Undertow> >, "LLL" },
  { 40, &Probe<Engine<plaits::ReedPipe> >, "LLL" },
  { 41, &Probe<Engine<plaits::PhaseFlock> >, "LLL" },
  { 42, &Probe<Engine<plaits::Rulefield> >, "LLL" },
  { 43, &Probe<Engine<plaits::SpectralSpiral> >, "L-L" },
  { 44, &Probe<Engine<plaits::ZFilter> >, "LLL" },
  { 45, &Probe<Engine<plaits::Toy> >, "LLL" },
  { 46, &Probe<Engine<plaits::CSaw> >, "LLL" },
  { 47, &Probe<Engine<plaits::RingMod> >, "LLL" },
  { 48, &Probe<Engine<plaits::Fold> >, "LLL" },
  { 49, &Probe<Engine<plaits::Buzz> >, "LLL" },
  { 50, &Probe<Engine<plaits::DualSync> >, "LLL" },
  { 51, &Probe<Engine<plaits::GranularCloud> >, "LLL" },
  { 52, &Probe<Engine<plaits::Morph> >, "LLL" },
  { 53, &Probe<Engine<plaits::NoiseBank> >, "LLL" },
  { 54, &Probe<Engine<plaits::ParticleBurst> >, "LLL" },
  { 55, &Probe<Engine<plaits::SawSquare> >, "LLL" },
  { 56, &Probe<Engine<plaits::SawSwarm> >, "LLL" },
  { 57, &Probe<Engine<plaits::Vowel> >, "LLL" },
  { 58, &Probe<Engine<plaits::Harmonics> >, "LLL" },
  { 59, &Probe<Engine<plaits::Vosim> >, "LLL" },
  { 60, &Probe<Engine<plaits::Plucked> >, "TLT" },
  { 61, &Probe<Engine<plaits::Blown> >, "LLL" },
  { 62, &Probe<Engine<plaits::StruckBell> >, "LLT" },
  { 63, &Probe<Engine<plaits::StruckDrum> >, "LLL" },
  { 64, &Probe<Engine<plaits::Kick> >, "LLT" },
  { 65, &Probe<Engine<plaits::Snare> >, "TLL" },
  { 66, &Probe<Engine<plaits::Cymbal> >, "LLL" },
  { 67, &Probe<Engine<plaits::WaveScan> >, "LLL" },
  { 68, &Probe<Engine<plaits::WaveParaphonic> >, "LLL" },
  { 69, &Probe<Engine<plaits::Fluted> >, "LLL" },
  { 70, &Probe<Engine<plaits::QuestionMark> >, "LLL" },
  { 71, &Probe<Engine<plaits::VirtualAnalogVariant> >, "LLL" },
  { 72, &Probe<Engine<plaits::Bowed> >, "LLL" },
  { 73, &Probe<Engine<plaits::SubOscillator> >, "LLL" },
  { 74, &Probe<Engine<plaits::DigitalModulation> >, "LLL" },
  { 75, &Probe<Engine<plaits::SawComb> >, "LLL" },
  { 76, &Probe<Engine<plaits::VowelFof> >, "LLL" },
  { 77, &Probe<Engine<plaits::RawFm> >, "LLL" },
  { 78, &Probe<Engine<plaits::Triple> >, "LLL" },
  { 79, &Probe<Engine<plaits::Bytebeat> >, "LLL" },
  { 80, &Probe<Engine<plaits::DiatonicChord> >, "LLL" },
  { 81, &Probe<Engine<plaits::ScaleStack> >, "LLL" },
  { 82, &Probe<Engine<plaits::WavetableChord> >, "LLL" },
  { 83, &Probe<Engine<plaits::WavetableScaleStack> >, "LLL" },
  { 84, &Probe<Engine<plaits::Shakers> >, "LLL" },
  { 85, &Probe<Engine<plaits::Brass> >, "LLL" },
  { 86, &Probe<Engine<plaits::Helix> >, "LLL" },
  { 87, &Probe<Engine<plaits::Skins> >, "LLL" },
  { 88, &Probe<Engine<plaits::CircuitZaps> >, "LLL" },
  { 89, &Probe<Engine<plaits::Metalwork> >, "TLL" },
  { 90, &Probe<Engine<plaits::Clap> >, "LLL" },
  { 91, &Probe<Engine<plaits::AnalogPercussion> >, "LLL" },
  { 92, &Probe<Engine<plaits::FreshetsFormant> >, "LLL" },
  { 93, &Probe<Engine<plaits::BubbleTime> >, "LLL" },
  { 94, &Probe<Engine<plaits::ZxPhase48k> >, "LLL" },
  { 95, &Probe<Engine<plaits::ZxPulse48k> >, "LLL" },
  { 96, &Probe<Engine<plaits::Acid> >, "LLL" },
  { 97, &Probe<Engine<plaits::ChordsSupersaw> >, "LLL" },
  { 98, &Probe<Engine<plaits::SpeechSounds> >, "LLL" },
  { 99, &Probe<Engine<plaits::LPCWords> >, "LLT" },
};

void TestModelControls() {
  float library_ram[36 * 1024 / sizeof(float)];
  float scratch[beads::kSpeechLibraryScratchSize / sizeof(float)];
  stmlib::BufferAllocator banks(library_ram, sizeof(library_ram));
  for (int i = 0; i < LPC_SPEECH_SYNTH_NUM_WORD_BANKS; ++i) {
    stmlib::BufferAllocator allocator(scratch, sizeof(scratch));
    decoded_banks[i].Init(plaits::word_banks_,
        LPC_SPEECH_SYNTH_NUM_WORD_BANKS, &allocator);
    decoded_banks[i].Decode(i, &banks);
  }
  library.exports[beads::SCALE_VOICES_NUM_SCALES] =
      &plaits::kScaleVoicesNumScales;
  test_checker.Start("TestModelControls");
  for (size_t i = 0; i < sizeof(kModels) / sizeof(kModels[0]); ++i) {
    char reads[4];
    kModels[i].probe(reads);
    if (strcmp(reads, kModels[i].reads)) {
      printf("Model %d reads %s\n", kModels[i].id, reads);
    }
    CHECK(!strcmp(reads, kModels[i].reads));
  }
}

}  // namespace

int main() {
  TestModelControls();
  return test_checker.failures() ? 1 : 0;
}
