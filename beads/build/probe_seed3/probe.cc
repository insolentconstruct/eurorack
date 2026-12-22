// Seed3 cycle probe: one Plaits or Rings voice beside Beads' granular engine,
// with the release's own classes and blob region. Cycles per 48 kHz 12-frame
// block, DSP only: no codec, UI or interrupts.
//
// Row words: tag, median, max, p99.9, deepest stack (bytes below _estack),
// check (output peak in 1/1000, or a count), min|max<<16 active grains, magic.
// Tag: group<<24 | model<<16 | variant<<8 | quality<<4 | stealing.
#include <new>
#include <string.h>
#include <algorithm>

#define private public
#define protected public
#include "beads/dsp/processor.h"
#include "beads/dsp/plaits_synth.h"
#include "beads/dsp/rings_synth.h"
#undef private
#undef protected

#include "beads/blob/plaits_blob.h"
#include "beads/blob/plaits_catalog.h"
#include "beads/blob/plaits_libraries.h"
#include "beads/blob/plaits_region.h"
#include "stmlib/utils/random.h"

using namespace beads;

extern "C" {
void probe_row(const uint32_t*);
void probe_kick();
extern uint32_t _ebss, _estack;
extern const uint8_t plaits_region_begin[];
}

enum Group {
  G_SETUP = 1, G_PANEL, G_STRESS, G_SIX, G_VOICE, G_SWITCH, G_SPEECH,
  G_VOICE_GRAINS, G_SWITCH_GRAINS, G_TWO_GRAINS, G_RINGS, G_RINGS_GRAINS,
  G_ALIAS
};
enum Note { CONTINUOUS, RETRIGGER, SPARSE };

const size_t kN = 12;
const unsigned kCount = 4096;
// The library arena in ITCM from address 32 (LINKMAP: 64 KiB minus 32).
const size_t kArenaSize = 65504;

static uint8_t chunk01[2 * 262144] __attribute__((section(".ramd1"), aligned(32)));
static uint8_t chunk2[262144] __attribute__((section(".ramd2"), aligned(32)));
static uint8_t small_buffer[65536] __attribute__((section(".ramd3"), aligned(32)));
static uint32_t cycles[kCount] __attribute__((section(".cycles")));
static uint8_t arena[kArenaSize] __attribute__((section(".itcm_arena"), aligned(32)));
static uint8_t voice_ram[kPlaitsVoiceRamSize] __attribute__((aligned(32)));

static Processor processor;
static PlaitsSynth plaits_synth;
static RingsSynth rings_synth;
static PlaitsRegion region;
static PlaitsLibraries libraries;
static PlaitsVoice voices[2];
static FloatFrame in[kN], out[kN];
static stmlib::GateFlags seed[kN];
static bool freeze[kN];
static float voice_out[2][kN];
static float check_peak;
static uint32_t grains_lo, grains_hi;

static inline uint32_t now() {
  __asm__ volatile("dsb; isb" ::: "memory");
  return *(volatile uint32_t*)0xE0001004;
}

// --- Stack high-water -------------------------------------------------------

static const uint32_t kPaint = 0xC5A3C5A3u;
static void __attribute__((noinline)) PaintStack() {
  uint32_t sp;
  __asm__ volatile("mov %0, sp" : "=r"(sp));
  volatile uint32_t* p = &_ebss;
  volatile uint32_t* top = reinterpret_cast<uint32_t*>((sp - 128) & ~3u);
  while (p < top) *p++ = kPaint;
}
static uint32_t __attribute__((noinline)) StackUsed() {
  volatile uint32_t* p = &_ebss;
  while (*p == kPaint) ++p;
  return uint32_t(&_estack) - uint32_t(p);
}

static void Emit(uint32_t tag, uint32_t median, uint32_t max, uint32_t p999,
                 uint32_t stack, uint32_t check, uint32_t grains) {
  uint32_t w[8] = { tag, median, max, p999, stack, check, grains, 0x524F5721u };
  probe_row(w);
}

static uint32_t Tag(int group, int model, int variant, int q, int stealing) {
  return group << 24 | (model & 0xFF) << 16 | (variant & 0xFF) << 8 |
      q << 4 | stealing;
}

static void Finish(uint32_t tag, unsigned count) {
  const uint32_t stack = StackUsed();
  std::sort(cycles, cycles + count);
  Emit(tag, cycles[count / 2], cycles[count - 1],
       cycles[(count * 999 + 999) / 1000 - 1], stack,
       uint32_t(check_peak * 1000.0f), grains_lo | grains_hi << 16);
}

static void Begin() {
  check_peak = 0.0f;
  grains_lo = 32;
  grains_hi = 0;
  PaintStack();
}

static void Peak(const float* v) {
  for (size_t i = 0; i < kN; ++i) check_peak = std::max(check_peak, fabsf(v[i]));
}

// --- Granular engine --------------------------------------------------------

template<typename GP> static void Prime(GP& gp, unsigned b) {
  for (unsigned g = 0; g < 32; ++g) {
    float delay = 4096.0f + float((g * 337 + b * 19) % 16000);
    gp.granular_player_.grain_[g].Start(&gp.stereo_delay_line_, delay, 4.0f,
        1000.0f, 0.5f, 0.1f, float(g) / 32, 0.0f);
  }
}

static Processor::Media media;
static bool stress;
static unsigned block;

static void StartProcessor(Processor::Media m, bool legacy, bool primed,
                           bool alias) {
  memset(chunk01, 0, sizeof(chunk01));
  memset(chunk2, 0, sizeof(chunk2));
  memset(small_buffer, 0, sizeof(small_buffer));
  memset(static_cast<void*>(&processor), 0, sizeof(processor));
  stmlib::Random::Seed(0x12345678);
  // alias: the second chunk doubles the first, leaving its 256 KiB free.
  uint8_t* buffers[] = { chunk01, alias ? chunk01 : chunk01 + 262144, chunk2 };
  processor.Init(buffers, reinterpret_cast<uint16_t*>(small_buffer));
  processor.Configure(m, false);
  processor.set_legacy_stealing(legacy);
  media = m;
  stress = primed;
  block = 0;
}

// The heavy patch (the module's panel); primed holds 32 grains at +4x.
static void __attribute__((noinline)) Grains() {
  if (stress) {
    for (size_t i = 0; i < kN; ++i) {
      seed[i] = i ? stmlib::GATE_FLAG_LOW : stmlib::GateFlags(
          stmlib::GATE_FLAG_RISING | stmlib::GATE_FLAG_HIGH);
    }
    if (media == Processor::MEDIA_DIGITAL) {
      Prime(processor.processor_digital_, block);
    } else {
      Prime(processor.processor_clean_tape_, block);
    }
  }
}

static void __attribute__((noinline)) Process() {
  Parameters p = {};
  p.time.base = 0.5f;
  p.size.base = 0.85f;
  p.shape.base = 0.5f;
  p.pitch.base = 24.0f;
  ModulatedParameter density = { 0.95f, 0.0f };
  Processor::MixParameters mix = { 0.8f, 0.8f, 0.7f, false };
  processor.Process(stress ? SEED_BUTTON_STATE_OFF : SEED_BUTTON_STATE_ON,
      seed, freeze, density, p, mix, in, out, kN);
  ++block;
}

static void NoiseInput() {
  for (unsigned i = 0; i < kN; ++i) {
    in[i].l = float(int((block * kN + i) * 73 % 2048) - 1024) / 8192.0f;
    in[i].r = float(int((block * kN + i) * 137 % 2048) - 1024) / 8192.0f;
  }
}

static void CountGrains() {
  uint32_t a = media == Processor::MEDIA_DIGITAL
      ? processor.processor_digital_.granular_player_.CountActiveGrains()
      : processor.processor_clean_tape_.granular_player_.CountActiveGrains();
  grains_lo = std::min(grains_lo, a);
  grains_hi = std::max(grains_hi, a);
}

static void WarmProcessor() {
  for (unsigned b = 0; b < 16000; ++b) {
    NoiseInput();
    Grains();
    Process();
    probe_kick();
  }
}

static void GranularRow(uint32_t tag) {
  Begin();
  for (unsigned b = 0; b < kCount; ++b) {
    NoiseInput();
    Grains();
    const uint32_t start = now();
    Process();
    cycles[b] = now() - start;
    CountGrains();
    Peak(&out[0].l);
    probe_kick();
  }
  Finish(tag, kCount);
}

// --- Plaits voice -----------------------------------------------------------

static void StartVoice(int v, uint8_t* ram) {
  voices[v].set_region(&region);
  voices[v].set_libraries(&libraries);
  voices[v].Init(ram);
}

static PlaitsPatch patch;
static unsigned note_block;

static void SetPatch(int model) {
  patch.model = model;
  patch.note = kPlaitsRootNote + 0.0f;
  patch.harmonics = patch.timbre = patch.morph = 0.5f;
}

// Fastest re-trigger: a rising edge every second block.
static inline int Trigger(Note note) {
  if (note == CONTINUOUS) return plaits::TRIGGER_UNPATCHED;
  const unsigned period = note == RETRIGGER ? 2 : 400;
  return note_block % period == 0
      ? plaits::TRIGGER_RISING_EDGE | plaits::TRIGGER_HIGH
      : plaits::TRIGGER_LOW;
}

static void __attribute__((noinline)) RenderVoice(int v, int trigger) {
  voices[v].Render(patch, trigger, false, 0.5f, 16, voice_out[v], kN);
}

static void VoiceToInput(int num) {
  for (size_t i = 0; i < kN; ++i) {
    float s = voice_out[0][i];
    if (num == 2) s += voice_out[1][i];
    in[i].l = in[i].r = s * 0.5f;
  }
}

// bank_sweep steps HARMONICS through Speech's word banks every 64 blocks.
static inline void Sweep() {
  patch.harmonics = float((note_block / 64) % 16) / 15.0f;
}

static void VoiceRow(uint32_t tag, int model, Note note, bool sweep) {
  SetPatch(model);
  note_block = 0;
  StartVoice(0, voice_ram);
  for (unsigned b = 0; b < 1000; ++b, ++note_block) {
    if (sweep) Sweep();
    RenderVoice(0, Trigger(note));
    probe_kick();
  }
  Begin();
  for (unsigned b = 0; b < kCount; ++b, ++note_block) {
    if (sweep) Sweep();
    const uint32_t start = now();
    RenderVoice(0, Trigger(note));
    cycles[b] = now() - start;
    Peak(voice_out[0]);
    probe_kick();
  }
  Finish(tag, kCount);
}

// The first block of a model, 64 times, from another model that had played.
static void SwitchRow(uint32_t tag, int from, int to) {
  StartVoice(0, voice_ram);
  note_block = 0;
  Begin();
  for (unsigned r = 0; r < 64; ++r) {
    SetPatch(from);
    for (unsigned b = 0; b < 16; ++b, ++note_block) {
      RenderVoice(0, Trigger(RETRIGGER));
      probe_kick();
    }
    SetPatch(to);
    const uint32_t start = now();
    RenderVoice(0, plaits::TRIGGER_RISING_EDGE | plaits::TRIGGER_HIGH);
    cycles[r] = now() - start;
    Peak(voice_out[0]);
    probe_kick();
  }
  Finish(tag, 64);
}

// num voices and the grains on their sum; the whole is timed.
static void VoiceGrainsRow(uint32_t tag, int model, Note note, int num,
                           uint8_t* ram2) {
  SetPatch(model);
  note_block = 0;
  StartVoice(0, voice_ram);
  if (num == 2) StartVoice(1, ram2);
  for (unsigned b = 0; b < 600; ++b, ++note_block) {
    const int t = Trigger(note);
    for (int v = 0; v < num; ++v) RenderVoice(v, t);
    VoiceToInput(num);
    Grains();
    Process();
    probe_kick();
  }
  Begin();
  for (unsigned b = 0; b < kCount; ++b, ++note_block) {
    Grains();
    const int t = Trigger(note);
    const uint32_t start = now();
    for (int v = 0; v < num; ++v) RenderVoice(v, t);
    VoiceToInput(num);
    Process();
    cycles[b] = now() - start;
    CountGrains();
    Peak(voice_out[0]);
    probe_kick();
  }
  Finish(tag, kCount);
}

// A model change every 32 blocks, through all 24, with the grains.
static void SwitchGrainsRow(uint32_t tag) {
  SetPatch(0);
  note_block = 0;
  StartVoice(0, voice_ram);
  Begin();
  for (unsigned b = 0; b < kCount; ++b, ++note_block) {
    patch.model = (b / 32 * 7) % 24;
    Grains();
    const int t = Trigger(RETRIGGER);
    const uint32_t start = now();
    RenderVoice(0, t);
    VoiceToInput(1);
    Process();
    cycles[b] = now() - start;
    CountGrains();
    probe_kick();
  }
  Finish(tag, kCount);
}

// --- Control: the six-voice synth as the module's Plaits row ----------------

static void SixRow(int model) {
  // The synth borrows bank 0 as in the firmware.
  memset(chunk01, 0, kPlaitsSynthRamSize);
  memset(small_buffer, 0, sizeof(small_buffer));
  memset(static_cast<void*>(&plaits_synth), 0, sizeof(plaits_synth));
  stmlib::Random::Seed(0x12345678);
  plaits_synth.Init(reinterpret_cast<uint16_t*>(small_buffer));
  plaits_synth.set_region(&region);
  plaits_synth.InitVoices(chunk01);
  // Stock banks: green 8-15, red 16-23, yellow 0-7.
  const int bank = model >= 16 ? 1 : (model >= 8 ? 0 : 2);
  plaits_synth.set_bank(bank);
  Parameters p = {};
  p.time.base = 0.5f;
  p.size.base = 0.85f;
  p.shape.base = 0.5f;
  p.pitch.base = 24.0f;
  ModulatedParameter density = { 0.95f, 0.0f };
  Processor::MixParameters mix = {
      (float(model % 8) + 0.5f) / 8.0f, 0.5f, 0.0f, false };
  Begin();
  for (unsigned b = 0; b < 1000 + kCount; ++b) {
    const uint32_t start = now();
    plaits_synth.Render(SEED_BUTTON_STATE_LOCKED, NULL, freeze,
        Synth::RESOLUTION_16_BIT, density, p, mix, out, kN);
    const uint32_t elapsed = now() - start;
    if (b >= 1000) cycles[b - 1000] = elapsed;
    Peak(&out[0].l);
    probe_kick();
  }
  Finish(Tag(G_SIX, model, 0, 3, 0), kCount);
}

// --- Rings voice ------------------------------------------------------------

static void* rings_context;
static RingsSynthControls rings_controls;
static RingsSynthRenderFn rings_render;
static float rings_l[kN], rings_r[kN];
static size_t rings_ram_size;

static void StartRings(int zone) {
  const uint8_t* blob = region.synth_blob();
  PlaitsBlobSynthHeader h;
  memcpy(&h, blob, sizeof(h));
  uint8_t* ram = chunk01 + 262144;
  rings_ram_size = h.ram_size;
  memset(ram, 0, 262144);
  stmlib::Random::Seed(0x12345678);
  RingsSynthInitFn init = reinterpret_cast<RingsSynthInitFn>(
      blob + h.init_offset);
  RingsSynthConfigureFn configure = reinterpret_cast<RingsSynthConfigureFn>(
      blob + h.configure_offset);
  rings_render = reinterpret_cast<RingsSynthRenderFn>(blob + h.render_offset);
  rings_context = init(ram, 262144, &plaits_blob_services);
  rings_synth.Init();
  RingsSynthTarget target;
  target.core = zone < 6 ? 0 : 1;
  target.model = zone < 6 ? zone : 0;
  target.polyphony = 1;
  target.fx = zone < 6 ? kRingsDefaultFx : zone - 6;
  rings_synth.ComputeControls(0.0f, 0.5f, 0.85f, 0.5f, 0.8f, false, false,
      false, false, &rings_controls);
  configure(rings_context, &target, &rings_controls, true);
}

// period 0: never strummed.
static void __attribute__((noinline)) RenderRings(unsigned period) {
  rings_synth.ComputeControls(0.0f, 0.5f, 0.85f, 0.5f, 0.8f, false,
      period && note_block % period == 0, false, false, &rings_controls);
  rings_render(rings_context, &rings_controls, rings_l, rings_r, kN);
}

static const unsigned kStrum[3] = { 0, 400, 2 };

static void RingsRow(int zone, int variant) {
  StartRings(zone);
  note_block = 0;
  for (unsigned b = 0; b < 1000; ++b, ++note_block) {
    RenderRings(b == 0 ? 1 : kStrum[variant]);
    probe_kick();
  }
  Begin();
  for (unsigned b = 0; b < kCount; ++b, ++note_block) {
    const uint32_t start = now();
    RenderRings(kStrum[variant]);
    cycles[b] = now() - start;
    Peak(rings_l);
    probe_kick();
  }
  Finish(Tag(G_RINGS, zone, variant, 3, 0), kCount);
}

static void RingsGrainsRow(uint32_t tag, int zone, int variant) {
  StartRings(zone);
  note_block = 0;
  Begin();
  for (unsigned b = 0; b < 600 + kCount; ++b, ++note_block) {
    Grains();
    const uint32_t start = now();
    RenderRings(kStrum[variant]);
    for (size_t i = 0; i < kN; ++i) {
      in[i].l = rings_l[i] * 0.5f;
      in[i].r = rings_r[i] * 0.5f;
    }
    Process();
    const uint32_t elapsed = now() - start;
    if (b >= 600) {
      cycles[b - 600] = elapsed;
      CountGrains();
      Peak(rings_l);
    }
    probe_kick();
  }
  Finish(tag, kCount);
}

// --- Run --------------------------------------------------------------------

static const Processor::Media kQualities[2] = {
  Processor::MEDIA_DIGITAL, Processor::MEDIA_CLEAN_TAPE };
static const int kQualityId[2] = { 3, 1 };

extern "C" void probe_run() {
  region.set_library_ram(kArenaSize, kPlaitsVoiceRamSize);
  region.Read(plaits_region_begin,
      reinterpret_cast<const uint8_t*>(kPlaitsRegionEnd), kPlaitsBlobRelease,
      NULL, 0, kPlaitsDefaultLayout, kNumPlaitsDefaultSections,
      &plaits_blob_services, kPlaitsApprovedBlobs, kNumPlaitsApprovedBlobs);
  probe_kick();
  uint32_t models = 0;
  for (int m = 0; m < 24; ++m) models += region.has_blob(m) ? 1 : 0;
  libraries.Init(region, &plaits_blob_services, arena, kArenaSize,
      voice_ram, kPlaitsVoiceRamSize);
  Emit(Tag(G_SETUP, 0, 0, 0, 0), models, region.synth_blob() != NULL,
      libraries.num_libraries_, kPlaitsVoiceRamSize, sizeof(Processor),
      sizeof(PlaitsVoice));
  if (models != 24 || !region.synth_blob()) return;

  // Granular alone: the heavy patch, 32 grains primed, and the aliased
  // buffers the Rings and two-voice rows use.
  for (int q = 0; q < 2; ++q) {
    for (int s = 0; s < 2; ++s) {
      StartProcessor(kQualities[q], s == 0, false, false);
      WarmProcessor();
      GranularRow(Tag(G_PANEL, 0, 0, kQualityId[q], s));
      StartProcessor(kQualities[q], s == 0, true, false);
      WarmProcessor();
      GranularRow(Tag(G_STRESS, 0, 0, kQualityId[q], s));
    }
  }
  StartProcessor(Processor::MEDIA_DIGITAL, true, true, true);
  WarmProcessor();
  GranularRow(Tag(G_ALIAS, 0, 0, 3, 0));

  for (int m = 0; m < 24; ++m) SixRow(m);
  libraries.Init(region, &plaits_blob_services, arena, kArenaSize,
      voice_ram, kPlaitsVoiceRamSize);

  uint32_t worst[2] = { 0, 0 };
  int worst_model = 0;
  for (int m = 0; m < 24; ++m) {
    for (int n = 0; n < 2; ++n) {
      VoiceRow(Tag(G_VOICE, m, n, 0, 0), m, Note(n), false);
      if (cycles[kCount / 2] > worst[0]) {
        worst[0] = cycles[kCount / 2];
        worst_model = m;
      }
    }
  }
  for (int m = 0; m < 24; ++m) {
    SwitchRow(Tag(G_SWITCH, m, (m + 23) % 24, 0, 0), (m + 23) % 24, m);
  }
  for (int m = 2; m <= 4; ++m) SwitchRow(Tag(G_SWITCH, m, 8, 0, 0), 8, m);
  SwitchRow(Tag(G_SWITCH, 15, 8, 0, 0), 8, 15);
  VoiceRow(Tag(G_SPEECH, 15, 0, 0, 0), 15, CONTINUOUS, true);
  VoiceRow(Tag(G_SPEECH, 15, 1, 0, 0), 15, RETRIGGER, true);

  for (int q = 0; q < 2; ++q) {
    for (int s = 0; s < 2; ++s) {
      StartProcessor(kQualities[q], s == 0, true, false);
      WarmProcessor();
      for (int m = 0; m < 24; ++m) {
        for (int n = 0; n < 2; ++n) {
          VoiceGrainsRow(Tag(G_VOICE_GRAINS, m, n, kQualityId[q], s),
              m, Note(n), 1, NULL);
        }
      }
      SwitchGrainsRow(Tag(G_SWITCH_GRAINS, 0, 0, kQualityId[q], s));
    }
  }

  // Heavier control: two of the costliest voices; the second in AXI SRAM.
  for (int q = 0; q < 2; ++q) {
    for (int s = 0; s < 2; ++s) {
      StartProcessor(kQualities[q], s == 0, true, true);
      WarmProcessor();
      for (int n = 0; n < 2; ++n) {
        VoiceGrainsRow(Tag(G_TWO_GRAINS, worst_model, n, kQualityId[q], s),
            worst_model, Note(n), 2, chunk01 + 262144);
      }
    }
  }

  for (int z = 0; z < 12; ++z) {
    for (int v = 0; v < 3; ++v) RingsRow(z, v);
  }
  Emit(Tag(G_SETUP, 0, 1, 0, 0), rings_ram_size, 0, 0, 0, 0, 0);
  for (int q = 0; q < 2; ++q) {
    for (int s = 0; s < 2; ++s) {
      StartProcessor(kQualities[q], s == 0, true, true);
      WarmProcessor();
      for (int z = 0; z < 12; ++z) {
        RingsGrainsRow(Tag(G_RINGS_GRAINS, z, 1, kQualityId[q], s), z, 1);
        RingsGrainsRow(Tag(G_RINGS_GRAINS, z, 2, kQualityId[q], s), z, 2);
      }
    }
  }
}
