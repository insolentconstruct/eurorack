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
// Bandwidth filter tests: the filter alone, then through the processor.
//
// BANDWIDTH_GOLDEN_CAPTURE leaves only the hashes of the stock processor, to build
// on the commit without the filter.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "beads/test/test_checker.h"
#include "beads/test/test_runner.h"

#define private public
#include "beads/dsp/processor.h"
#undef private

#include "stmlib/utils/random.h"

using namespace beads;

const double kTwoPi = 6.283185307179586;

struct Rig {
  uint8_t banks[3][256 * 1024];
  uint16_t reverb[32768];
  Processor processor;
  Parameters parameters;
  ModulatedParameter density;
  Processor::MixParameters mix;
  int sample;
  float frequency;
  float amplitude;
  SeedButtonState seed;
  bool frozen;
  bool manual;
  bool delay_requested;

  Rig() : sample(0), frequency(750.0f), amplitude(0.2f),
      seed(SEED_BUTTON_STATE_LOCKED), frozen(false), manual(false),
      delay_requested(false) {
    stmlib::Random::Seed(0x21);
    memset(banks, 0, sizeof(banks));
    memset(reverb, 0, sizeof(reverb));
    // As the firmware's static object.
    memset(static_cast<void*>(&processor), 0, sizeof(processor));
    memset(&parameters, 0, sizeof(parameters));
    memset(&density, 0, sizeof(density));
    memset(&mix, 0, sizeof(mix));
    uint8_t* buffers[3] = { banks[0], banks[1], banks[2] };
    processor.Init(buffers, reverb);
    parameters.size.base = 0.5f;
    parameters.shape.base = 0.5f;
    density.base = 0.85f;
    mix.dry_wet = 1.0f;
  }

  void Block(std::vector<FloatFrame>* capture) {
    const int sr = int(processor.sample_rate());
    const int size = sr / 4000;
    FloatFrame in[12];
    FloatFrame out[12];
    bool freeze[12];
    std::fill(&freeze[0], &freeze[12], frozen);
    for (int i = 0; i < size; ++i) {
      in[i].l = amplitude * sin(kTwoPi * frequency * (sample % sr) / sr);
      in[i].r = -0.5f * in[i].l;
      ++sample;
    }
    if (manual) {
      processor.ProcessManualDelay(delay_requested, seed, NULL, freeze,
          density, parameters, mix, in, out, size);
    } else {
      processor.Process(seed, NULL, freeze, density, parameters, mix,
          in, out, size);
    }
    processor.Buffer();
    if (capture) {
      capture->insert(capture->end(), out, out + size);
    }
  }

  void Run(int blocks) {
    while (blocks--) {
      Block(NULL);
    }
  }

  std::vector<FloatFrame> Capture(int blocks) {
    std::vector<FloatFrame> audio;
    while (blocks--) {
      Block(&audio);
    }
    return audio;
  }
};

uint32_t Hash(uint32_t hash, const std::vector<FloatFrame>& audio) {
  const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&audio[0]);
  for (size_t i = 0; i < audio.size() * sizeof(FloatFrame); ++i) {
    hash = (hash ^ bytes[i]) * 16777619u;
  }
  return hash;
}

// Granular, delay and Spectral, mono and stereo, with the filter off: without
// other options, and with TIME scan and Gentle mix.
uint32_t OffHash(int media, int mode, bool options) {
  uint32_t hash = 2166136261u;
  for (int mono = 0; mono < 2; ++mono) {
    Rig* r = new Rig;
    r->processor.set_time_scan(options);
    r->processor.set_gentle_mix(options);
    r->processor.set_spectral(mode == 2);
    r->processor.Configure(Processor::Media(media), mono);
    r->parameters.size.attenuverter = -0.6f;
    r->parameters.size.base = mode == 1 ? 1.0f : 0.5f;
    r->mix.dry_wet = 0.7f;
    r->mix.feedback = 0.4f;
    hash = Hash(hash, r->Capture(mode == 1 ? 9000 : 3000));
    delete r;
  }
  return hash;
}

// Captured on fbc52eda, the commit without the filter.
const uint32_t kStockHashes[2][3][4] = {
  {
    { 0xa5cc46de, 0x6443cd8a, 0xb113d883, 0x17873970 },
    { 0xeb62f730, 0xfe77d490, 0x9f03ba9c, 0xc107d571 },
    { 0x5b95043f, 0xd5d41bcd, 0x3009e269, 0x5db88b40 },
  },
  {
    { 0xe0675377, 0xdec699e5, 0xc84a2f18, 0x69792a3f },
    { 0x4d984166, 0xa97a1b50, 0x5581aa85, 0xe36ff993 },
    { 0x759f08bf, 0x2c4b3112, 0x3ba032e7, 0xc546f081 },
  },
};

void TestBandwidthOffHashes() {
  test_checker.Start("TestBandwidthOffHashes");
  for (int options = 0; options < 2; ++options) {
    for (int mode = 0; mode < 3; ++mode) {
      for (int media = 0; media < 4; ++media) {
        const uint32_t hash = OffHash(media, mode, options);
#ifdef BANDWIDTH_GOLDEN_CAPTURE
        printf("GOLDEN %d %d %d 0x%08x\n", options, mode, media, hash);
#else
        CHECK(hash == kStockHashes[options][mode][media]);
#endif  // BANDWIDTH_GOLDEN_CAPTURE
      }
    }
  }
}

#ifndef BANDWIDTH_GOLDEN_CAPTURE

// Gain in dB of a settled filter at one control position.
float Gain(float offset, float frequency, float sample_rate) {
  BandwidthFilter filter;
  filter.Init();
  const size_t size = size_t(sample_rate) / 4000;
  const int blocks = 1600;
  double in_energy = 0.0;
  double out_energy = 0.0;
  int sample = 0;
  for (int block = 0; block < blocks; ++block) {
    FloatFrame frames[12];
    float in[12];
    for (size_t i = 0; i < size; ++i) {
      in[i] = 0.5f * sin(kTwoPi * frequency * sample++ / sample_rate);
      frames[i].l = frames[i].r = in[i];
    }
    filter.Process(offset, sample_rate, frames, size);
    if (block >= blocks / 2) {
      for (size_t i = 0; i < size; ++i) {
        in_energy += in[i] * in[i];
        out_energy += frames[i].r * frames[i].r;
      }
    }
  }
  return 10.0f * log10(out_energy / in_energy + 1e-20);
}

void TestBandwidthResponse() {
  test_checker.Start("TestBandwidthResponse");
  const float rates[] = { 24000.0f, 32000.0f, 48000.0f };
  for (int i = 0; i < 3; ++i) {
    const float sr = rates[i];
    // -3 dB within 5% of the cutoff.
    CHECK(Gain(-0.5f, 183.75f * 0.95f, sr) > -3.01f);
    CHECK(Gain(-0.5f, 183.75f * 1.05f, sr) < -3.01f);
    CHECK(Gain(-0.5f, 1000.0f, sr) < -25.0f);
    CHECK(Gain(0.5f, 2940.0f * 1.05f, sr) > -3.01f);
    CHECK(Gain(0.5f, 2940.0f * 0.95f, sr) < -3.01f);
    CHECK(Gain(0.5f, 100.0f, sr) < -40.0f);
  }
}

void TestBandwidthNoResonance() {
  test_checker.Start("TestBandwidthNoResonance");
  const float rates[] = { 24000.0f, 32000.0f, 48000.0f };
  float peak = -100.0f;
  for (int i = 0; i < 3; ++i) {
    for (int position = -10; position <= 10; ++position) {
      for (float f = 40.0f; f < 0.45f * rates[i]; f *= 1.25f) {
        peak = std::max(peak, Gain(position * 0.05f, f, rates[i]));
      }
    }
  }
  printf("peak gain %.3f dB\n", peak);
  CHECK(peak < 0.1f);
}

// A block of a sine, or of silence; returns whether it came out unchanged.
bool FilterBlock(BandwidthFilter* filter, float target, float amplitude,
    int* sample, FloatFrame* frames) {
  FloatFrame in[12];
  for (int i = 0; i < 12; ++i) {
    in[i].l = amplitude * sin(kTwoPi * 330.0 * *sample / 48000.0);
    in[i].r = 0.5f * in[i].l;
    ++*sample;
  }
  memcpy(frames, in, sizeof(in));
  filter->Process(target, 48000.0f, frames, 12);
  return !memcmp(frames, in, sizeof(in));
}

void TestBandwidthBypass() {
  test_checker.Start("TestBandwidthBypass");
  BandwidthFilter filter;
  filter.Init();
  FloatFrame frames[12];
  int sample = 0;
  CHECK(FilterBlock(&filter, 0.0f, 0.5f, &sample, frames));
  for (int side = -1; side <= 1; side += 2) {
    for (int again = -1; again <= 1; again += 2) {
      // Drive one side, then park at the centre.
      for (int i = 0; i < 1000; ++i) {
        FilterBlock(&filter, 0.5f * side, 0.5f, &sample, frames);
      }
      CHECK(!filter.bypassed());
      // Centre to end is 25 ms: 100 blocks.
      for (int i = 0; i < 101; ++i) {
        FilterBlock(&filter, 0.0f, 0.5f, &sample, frames);
      }
      CHECK(filter.bypassed());
      CHECK(FilterBlock(&filter, 0.0f, 0.5f, &sample, frames));
      // After a dwell nothing of the old input comes back.
      float peak = 0.0f;
      for (int i = 0; i < 200; ++i) {
        FilterBlock(&filter, 0.5f * again, 0.0f, &sample, frames);
        for (int j = 0; j < 12; ++j) {
          peak = std::max(peak, fabsf(frames[j].l));
        }
      }
      CHECK(peak == 0.0f);
      for (int i = 0; i < 101; ++i) {
        FilterBlock(&filter, 0.0f, 0.5f, &sample, frames);
      }
    }
  }
  // The other side is reached through exact bypass.
  for (int i = 0; i < 200; ++i) {
    FilterBlock(&filter, -0.5f, 0.5f, &sample, frames);
  }
  int bypassed = 0;
  for (int i = 0; i < 300; ++i) {
    FilterBlock(&filter, 0.5f, 0.5f, &sample, frames);
    bypassed += filter.bypassed();
  }
  CHECK(bypassed == 1);
  CHECK(filter.offset_ == 0.5f);
}

// The first sample of a block in which the high-pass moves one step, against
// the same block with the knob still.
void TestBandwidthCutoffRamp() {
  test_checker.Start("TestBandwidthCutoffRamp");
  float worst = 0.0f;
  for (int phase = 0; phase < 16; ++phase) {
    BandwidthFilter still;
    BandwidthFilter moved;
    still.Init();
    moved.Init();
    FloatFrame a[12];
    FloatFrame b[12];
    int sample = phase;
    for (int block = 0; block <= 400; ++block) {
      for (int i = 0; i < 12; ++i) {
        a[i].l = a[i].r = sin(kTwoPi * 2940.0 * sample++ / 48000.0);
        b[i] = a[i];
      }
      still.Process(0.49f, 48000.0f, a, 12);
      moved.Process(block == 400 ? 0.5f : 0.49f, 48000.0f, b, 12);
    }
    CHECK(moved.offset_ > still.offset_);
    worst = std::max(worst, fabsf(b[0].l - a[0].l));
  }
  printf("first sample step %.5f\n", worst);
  // Taken at once, the new cutoff moves it by about 0.007.
  CHECK(worst < 0.0015f);
}

// Largest step between samples, either channel, including from the last.
float MaxStep(const std::vector<FloatFrame>& audio, size_t from) {
  float step = 0.0f;
  for (size_t i = std::max(from, size_t(1)); i < audio.size(); ++i) {
    step = std::max(step, fabsf(audio[i].l - audio[i - 1].l));
    step = std::max(step, fabsf(audio[i].r - audio[i - 1].r));
  }
  return step;
}

// The largest step during an event, and in the settled sound around it.
struct Steps {
  std::vector<FloatFrame> audio;
  size_t begin;
  float event;
  float settled;
  // 2001 blocks end away from a zero crossing, where a jump would hide.
  explicit Steps(Rig* r) {
    audio = r->Capture(2001);
    begin = audio.size();
  }
  void Run(Rig* r, int blocks) {
    while (blocks--) {
      r->Block(&audio);
    }
  }
  void Finish(Rig* r) {
    const size_t end = audio.size();
    const std::vector<FloatFrame> before(
        audio.begin(), audio.begin() + begin);
    const std::vector<FloatFrame> during(
        audio.begin() + begin - 1, audio.begin() + end);
    Run(r, 400);
    const size_t from = audio.size();
    Run(r, 2000);
    event = MaxStep(during, 1);
    settled = std::max(MaxStep(before, 1), MaxStep(audio, from));
    // Silence would make a comparison pass vacuously.
    CHECK(settled > 0.001f);
  }
};

// Grains overlap into a steady tone at the lowest density.
Rig* BandwidthRig(float attenuverter) {
  Rig* r = new Rig;
  r->processor.set_bandwidth(1);
  r->density.base = 0.0f;
  r->parameters.size.attenuverter = attenuverter;
  r->Run(4000);
  return r;
}

void CheckSteps(const char* name, float event, float reference) {
  printf("%s step ratio %.2f\n", name, event / reference);
  CHECK(event < 1.5f * reference);
}

void TestBandwidthClicks() {
  test_checker.Start("TestBandwidthClicks");
  // The unfiltered tone's steps: a filtered one only has smaller ones.
  float dry;
  {
    Rig* r = BandwidthRig(0.0f);
    dry = MaxStep(r->Capture(2000), 1);
    CHECK(dry > 0.001f);
    delete r;
  }
  {
    // The control: a hard switch to bypass is seen by the measure.
    Rig* r = BandwidthRig(-1.0f);
    Steps steps(r);
    r->processor.bandwidth_filter_.Reset();
    r->parameters.size.attenuverter = 0.0f;
    steps.Run(r, 1);
    steps.Finish(r);
    printf("hard switch step ratio %.2f\n", steps.event / dry);
    CHECK(steps.event > 1.5f * dry);
    delete r;
  }
  {
    Rig* r = BandwidthRig(-1.0f);
    Steps steps(r);
    for (int i = 0; i <= 400; ++i) {
      r->parameters.size.attenuverter = -1.0f + i / 200.0f;
      steps.Run(r, 1);
    }
    steps.Finish(r);
    CheckSteps("sweep", steps.event, dry);
    delete r;
  }
  for (int side = -1; side <= 1; side += 2) {
    Rig* r = BandwidthRig(side);
    for (int cv = 1; cv >= 0; --cv) {
      Steps steps(r);
      r->parameters.size.has_cv = cv;
      steps.Run(r, 200);
      steps.Finish(r);
      CheckSteps(cv ? "CV plug" : "CV unplug", steps.event, dry);
    }
    delete r;
  }
  {
    // One SEED-triggered grain, SIZE CV plugged as it starts.
    Rig* r = new Rig;
    r->processor.set_bandwidth(1);
    r->parameters.size.attenuverter = -0.7f;
    r->density.base = 0.5f;
    r->seed = SEED_BUTTON_STATE_OFF;
    r->Run(4000);
    std::vector<FloatFrame> reference;
    for (int plug = 0; plug < 2; ++plug) {
      r->parameters.size.has_cv = false;
      r->Run(8000);
      std::vector<FloatFrame> audio;
      r->seed = SEED_BUTTON_STATE_ON;
      r->parameters.size.has_cv = plug;
      for (int i = 0; i < 4000; ++i) {
        r->Block(&audio);
        r->seed = SEED_BUTTON_STATE_OFF;
      }
      if (!plug) {
        reference = audio;
      } else {
        CHECK(MaxStep(reference, 1) > 0.001f);
        CheckSteps("grain onset CV plug",
            MaxStep(audio, 1), MaxStep(reference, 1));
      }
    }
    delete r;
  }
  // Delay entry and exit have no larger steps than without the filter, also
  // with the reverb fed by the grains.
  for (int reverb = 0; reverb < 2; ++reverb) {
    for (int manual = 0; manual < 2; ++manual) {
      float event[3][2];
      float settled[3][2];
      for (int on = 0; on < 3; ++on) {
        Rig* r = new Rig;
        r->processor.set_bandwidth(on);
        r->processor.set_reverb_on_grains(reverb);
        r->mix.reverb_amount = reverb ? 0.6f : 0.0f;
        // At noon without the filter, so SIZE is not randomized either way.
        r->parameters.size.attenuverter = on ? -0.6f : 0.0f;
        r->density.base = 0.0f;
        r->manual = manual;
        r->Run(8000);
        for (int delay = 1; delay >= 0; --delay) {
          Steps steps(r);
          r->delay_requested = delay;
          r->parameters.size.base = delay && !manual ? 1.0f : 0.5f;
          steps.Run(r, 14000);
          steps.Finish(r);
          event[on][delay] = steps.event;
          settled[on][delay] = steps.settled;
          if (on && delay) {
            CHECK(r->processor.delay_mode_transition_ > 0.0f);
            CHECK(r->processor.bandwidth_filter_.bypassed());
          }
        }
        delete r;
      }
      for (int delay = 0; delay < 2; ++delay) {
        for (int on = 1; on < 3; ++on) {
          char name[64];
          snprintf(name, sizeof(name), "%s %s%s, value %d",
              manual ? "manual delay" : "delay", delay ? "entry" : "exit",
              reverb ? ", reverb on grains" : "", on);
          CheckSteps(name, event[on][delay],
              std::max(event[0][delay], std::max(settled[0][delay], dry)));
        }
      }
    }
  }
}

void TestBandwidthHandoffs() {
  test_checker.Start("TestBandwidthHandoffs");
  Rig* r = BandwidthRig(-0.6f);
  BandwidthFilter& filter = r->processor.bandwidth_filter_;
  CHECK(!filter.bypassed());
  r->parameters.size.has_cv = true;
  r->Run(101);
  CHECK(filter.bypassed());
  r->parameters.size.has_cv = false;
  r->Run(101);
  CHECK(!filter.bypassed());
  r->parameters.size.attenuverter = 0.15f;
  r->Run(101);
  CHECK(filter.bypassed());
  r->parameters.size.attenuverter = -0.6f;
  r->Run(101);
  // Delay empties the filter: SIZE CV patched meanwhile finds nothing of the
  // earlier sound to fade out into the reverb.
  r->parameters.size.base = 1.0f;
  int blocks = 0;
  while (r->processor.delay_mode_transition_ <= 0.0f && blocks < 8000) {
    r->Run(1);
    ++blocks;
  }
  CHECK(r->processor.delay_mode_transition_ > 0.0f);
  // The last block of grains has opened the filter with the mode fade: the
  // reset removes nothing from the reverb input.
  CHECK(filter.wet_ < 1.0e-5f);
  r->Run(4000);
  CHECK(filter.bypassed());
  r->parameters.size.has_cv = true;
  r->parameters.size.base = 0.5f;
  while (r->processor.delay_mode_transition_ > 0.0f && blocks < 16000) {
    r->Run(1);
    ++blocks;
  }
  // The first block of grains again.
  r->Run(1);
  CHECK(filter.bypassed());
  r->parameters.size.has_cv = false;
  r->Run(8000);
  CHECK(!filter.bypassed());
  // Reset, as after a reconfigure, it ramps in from bypass.
  r->processor.ResetBandwidth();
  CHECK(filter.bypassed());
  r->Run(1);
  CHECK(!filter.bypassed());
  CHECK(filter.offset_ > -0.006f);
  delete r;
}

// The output's hash, and the grains as they were left.
uint32_t KnobHash(bool on, float attenuverter, std::vector<uint8_t>* grains) {
  Rig* r = new Rig;
  r->processor.set_bandwidth(on);
  r->parameters.size.attenuverter = attenuverter;
  const uint32_t hash = Hash(2166136261u, r->Capture(6000));
  grains->clear();
  for (int i = 0; i < 32; ++i) {
    const DelayGrain& grain =
        r->processor.processor_digital_.granular_player_.grain(i);
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&grain);
    grains->insert(grains->end(), bytes, bytes + sizeof(grain));
  }
  delete r;
  return hash;
}

void TestBandwidthKnob() {
  test_checker.Start("TestBandwidthKnob");
  std::vector<uint8_t> off_grains;
  std::vector<uint8_t> grains;
  const uint32_t off = KnobHash(false, 0.0f, &off_grains);
  // The dead zone is the stock sound with the knob at noon.
  CHECK(KnobHash(true, 0.0f, &grains) == off);
  CHECK(KnobHash(true, 0.15f, &grains) == off);
  CHECK(KnobHash(true, -0.15f, &grains) == off);
  CHECK(KnobHash(false, 0.15f, &grains) != off);
  // Beyond it, SIZE and pan are still not randomized: the grains of noon.
  for (int side = -1; side <= 1; side += 2) {
    CHECK(KnobHash(true, 0.6f * side, &grains) != off);
    CHECK(grains == off_grains);
    KnobHash(false, 0.6f * side, &grains);
    CHECK(grains != off_grains);
  }
}

uint32_t SpectralHash(int value, int media, int mono) {
  Rig* r = new Rig;
  r->processor.set_bandwidth(value);
  r->processor.set_spectral(true);
  r->processor.Configure(Processor::Media(media), mono);
  r->frequency = 6000.0f;
  r->parameters.size.attenuverter = -1.0f;
  const std::vector<FloatFrame> audio = r->Capture(3000);
  // Silence would match silence.
  if (!value) {
    CHECK(MaxStep(audio, 1) > 0.001f);
  }
  delete r;
  return Hash(2166136261u, audio);
}

void TestBandwidthSpectral() {
  test_checker.Start("TestBandwidthSpectral");
  for (int media = 0; media < 4; ++media) {
    for (int mono = 0; mono < 2; ++mono) {
      const uint32_t off = SpectralHash(0, media, mono);
      CHECK(SpectralHash(1, media, mono) == off);
      CHECK(SpectralHash(2, media, mono) == off);
    }
  }
}

float FrozenRms(int value) {
  Rig* r = new Rig;
  r->processor.set_bandwidth(value);
  r->frequency = 6000.0f;
  r->Run(8000);
  r->frozen = true;
  r->amplitude = 0.0f;
  r->parameters.size.attenuverter = -1.0f;
  r->Run(4000);
  const std::vector<FloatFrame> audio = r->Capture(4000);
  double energy = 0.0;
  for (size_t i = 0; i < audio.size(); ++i) {
    energy += audio[i].l * audio[i].l;
  }
  delete r;
  return sqrt(energy / audio.size());
}

void TestBandwidthFrozen() {
  test_checker.Start("TestBandwidthFrozen");
  const float off = FrozenRms(0);
  CHECK(off > 0.01f);
  CHECK(FrozenRms(1) < 0.1f * off);
  CHECK(FrozenRms(2) < 0.1f * off);
}

// What was recorded with the knob fully CCW, played frozen with it centred.
float RecordedRms(int value, int resonator) {
  Rig* r = new Rig;
  r->processor.set_bandwidth(value);
  r->processor.set_resonator(resonator);
  r->frequency = 6000.0f;
  r->parameters.size.attenuverter = -1.0f;
  r->Run(8000);
  r->frozen = true;
  r->amplitude = 0.0f;
  r->parameters.size.attenuverter = 0.0f;
  r->Run(4000);
  const std::vector<FloatFrame> audio = r->Capture(4000);
  double energy = 0.0;
  for (size_t i = 0; i < audio.size(); ++i) {
    energy += audio[i].l * audio[i].l;
  }
  delete r;
  return sqrt(energy / audio.size());
}

uint32_t DryHash(int value) {
  Rig* r = new Rig;
  r->processor.set_bandwidth(value);
  r->frequency = 6000.0f;
  r->mix.dry_wet = 0.0f;
  r->parameters.size.attenuverter = -1.0f;
  const uint32_t hash = Hash(2166136261u, r->Capture(3000));
  delete r;
  return hash;
}

void TestBandwidthInput() {
  test_checker.Start("TestBandwidthInput");
  // Also through the resonator, before the buffer and in the feedback.
  const int placements[] = { 0, RESONATOR_BEFORE_BUFFER, RESONATOR_FEEDBACK };
  for (int i = 0; i < 3; ++i) {
    const float grains = RecordedRms(1, placements[i]);
    const float input = RecordedRms(2, placements[i]);
    printf("placement %d recorded rms %.5f, filtered %.5f\n",
        placements[i], grains, input);
    CHECK(grains > 0.001f);
    CHECK(input < 0.1f * grains);
  }
  CHECK(DryHash(2) == DryHash(0));

  // The input filter is in exact bypass in the last block of grains before
  // delay mode, and opens again from there on the way back.
  Rig* r = BandwidthRig(-1.0f);
  r->processor.set_bandwidth(2);
  r->Run(4000);
  BandwidthFilter& filter = r->processor.input_bandwidth_filter_;
  CHECK(filter.offset_ == -0.5f);
  r->parameters.size.base = 1.0f;
  int blocks = 0;
  while (r->processor.delay_mode_transition_ <= 0.0f && blocks < 8000) {
    r->Run(1);
    ++blocks;
  }
  CHECK(r->processor.delay_mode_transition_ > 0.0f);
  CHECK(filter.bypassed());
  r->parameters.size.base = 0.5f;
  while (r->processor.delay_mode_transition_ > 0.0f && blocks < 16000) {
    r->Run(1);
    ++blocks;
  }
  r->Run(1);
  CHECK(filter.offset_ > -0.011f);
  r->Run(4000);
  CHECK(filter.offset_ == -0.5f);
  r->parameters.size.has_cv = true;
  r->Run(101);
  CHECK(filter.bypassed());
  delete r;
}

#endif  // BANDWIDTH_GOLDEN_CAPTURE

int main(int argc, char** argv) {
  const HostTest tests[] = {
    { "TestBandwidthOffHashes", TestBandwidthOffHashes },
#ifndef BANDWIDTH_GOLDEN_CAPTURE
    { "TestBandwidthResponse", TestBandwidthResponse },
    { "TestBandwidthNoResonance", TestBandwidthNoResonance },
    { "TestBandwidthBypass", TestBandwidthBypass },
    { "TestBandwidthCutoffRamp", TestBandwidthCutoffRamp },
    { "TestBandwidthClicks", TestBandwidthClicks },
    { "TestBandwidthHandoffs", TestBandwidthHandoffs },
    { "TestBandwidthKnob", TestBandwidthKnob },
    { "TestBandwidthSpectral", TestBandwidthSpectral },
    { "TestBandwidthFrozen", TestBandwidthFrozen },
    { "TestBandwidthInput", TestBandwidthInput },
#endif  // BANDWIDTH_GOLDEN_CAPTURE
  };
  const int result = RunHostTests(argc, argv, tests,
      sizeof(tests) / sizeof(tests[0]));
  return result ? result : (test_checker.failures() ? 1 : 0);
}
