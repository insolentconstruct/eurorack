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
// Spectral engine tests: the CMSIS FFT against ShyFFT, the port against
// Clouds' own phase vocoder, and the engine inside Beads' processor.

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#ifdef USE_ARM_FFT
#include <arm_math.h>
#endif  // USE_ARM_FFT

#include "stmlib/fft/shy_fft.h"
#include "stmlib/utils/random.h"

#define private public
#include "beads/dsp/processor.h"
#undef private
#include "beads/dsp/pvoc/phase_vocoder.h"
#include "beads/dsp/pvoc/spectral_parameters.h"
#include "beads/resources.h"
#include "beads/test/clouds_pvoc_reference.h"
#include "beads/test/test_checker.h"
#include "beads/test/test_runner.h"

using namespace beads;

// GCC 12 (amd64), -ffp-contract=off. Qualities in Processor::Media order;
// the last is Digital with a mono input.
const uint32_t kSpectralHashes[5] = {
  0x32a15637, 0xfa72e678, 0x6c9ccbf6, 0x31c78673, 0x684fb5e1
};

const size_t kFftSize = 4096;

static uint32_t noise_state;

inline float Noise() {
  noise_state = noise_state * 1664525U + 1013904223U;
  return float(int32_t(noise_state)) / 2147483648.0f;
}

// Two partials and some noise per channel: spectra worth transforming.
void TestSignal(size_t t, float sample_rate, FloatFrame* frame) {
  const double time = double(t) / sample_rate;
  frame->l = 0.3f * float(sin(2.0 * M_PI * 220.0 * time)) +
      0.1f * float(sin(2.0 * M_PI * 1375.0 * time)) + 0.02f * Noise();
  frame->r = 0.25f * float(sin(2.0 * M_PI * 330.0 * time)) +
      0.12f * float(sin(2.0 * M_PI * 2900.0 * time)) + 0.02f * Noise();
}

#ifdef USE_ARM_FFT

// ShyFFT: split real/imaginary, Nyquist N/2; CMSIS: interleaved, Nyquist 1.
// Signs differ; only CMSIS inverse scales by 1/N.
void TestFftConventions() {
  test_checker.Start("TestFftConventions");
  static float frame[kFftSize];
  static float shy_in[kFftSize];
  static float shy_out[kFftSize];
  static float arm_in[kFftSize];
  static float arm_out[kFftSize];
  static stmlib::ShyFFT<float, kFftSize, stmlib::RotationPhasor> shy;
  arm_rfft_fast_instance_f32 arm;
  shy.Init();
  CHECK(arm_rfft_fast_init_f32(&arm, kFftSize) == ARM_MATH_SUCCESS);
  noise_state = 1;
  for (size_t i = 0; i < kFftSize; ++i) {
    frame[i] = Noise() * lut_sine_window_4096[i];
  }
  memcpy(shy_in, frame, sizeof(frame));
  memcpy(arm_in, frame, sizeof(frame));
  shy.Direct(shy_in, shy_out);
  arm_rfft_fast_f32(&arm, arm_in, arm_out, 0);

  const size_t half = kFftSize / 2;
  double power = 0.0;
  double error = 0.0;
  double unflipped = 0.0;
  for (size_t i = 0; i < half; ++i) {
    const double re = arm_out[2 * i];
    const double im = i ? -arm_out[2 * i + 1] : arm_out[1];
    power += shy_out[i] * shy_out[i] + shy_out[i + half] * shy_out[i + half];
    error += (re - shy_out[i]) * (re - shy_out[i]) +
        (im - shy_out[i + half]) * (im - shy_out[i + half]);
    if (i) {
      const double wrong = arm_out[2 * i + 1] - shy_out[i + half];
      unflipped += (re - shy_out[i]) * (re - shy_out[i]) + wrong * wrong;
    }
  }
  const double snr = 10.0 * log10(power / error);
  const double unflipped_snr = 10.0 * log10(power / unflipped);
  printf("Forward FFT: CMSIS vs ShyFFT %.1f dB, without the sign fix "
         "%.1f dB\n", snr, unflipped_snr);
  CHECK(snr > 100.0);
  CHECK(unflipped_snr < 10.0);

  // Inverse: CMSIS takes the interleaved layout and divides by N.
  for (size_t i = 0; i < half; ++i) {
    arm_in[2 * i] = shy_out[i];
    arm_in[2 * i + 1] = i ? -shy_out[i + half] : shy_out[half];
  }
  memcpy(shy_in, shy_out, sizeof(shy_out));
  shy.Inverse(shy_in, shy_out);
  arm_rfft_fast_f32(&arm, arm_in, arm_out, 1);
  power = error = 0.0;
  for (size_t i = 0; i < kFftSize; ++i) {
    const double expected = frame[i] * double(kFftSize);
    power += expected * expected;
    error += (shy_out[i] - expected) * (shy_out[i] - expected);
  }
  const double shy_snr = 10.0 * log10(power / error);
  power = error = 0.0;
  for (size_t i = 0; i < kFftSize; ++i) {
    const double scaled = arm_out[i] * double(kFftSize);
    power += shy_out[i] * shy_out[i];
    error += (scaled - shy_out[i]) * (scaled - shy_out[i]);
  }
  const double inverse_snr = 10.0 * log10(power / error);
  printf("Inverse FFT: CMSIS x N vs ShyFFT %.1f dB; ShyFFT round trip "
         "%.1f dB\n", inverse_snr, shy_snr);
  CHECK(inverse_snr > 100.0);
  CHECK(shy_snr > 90.0);
}

#endif  // USE_ARM_FFT

struct Scenario {
  const char* name;
  int num_channels;
  clouds_reference::Settings settings;
  int freeze_after;  // Blocks; negative: never.
  // With CMSIS, in dB. Coarse magnitude steps and the glitches' loudest-bin
  // choices turn rounding differences into whole steps.
  double min_snr;
};

const Scenario kScenarios[] = {
  { "neutral", 2,
    { 0.0f, 0.0f, false, false, 0.5f, 1.0f, 0.0f, 0.5f }, -1, 85.0 },
  { "shift and warp", 2,
    { 0.3f, 7.0f, false, false, 0.3f, 0.75f, 0.3f, 0.8f }, -1, 70.0 },
  { "down, sparse refresh", 1,
    { 0.8f, -5.0f, false, false, 0.7f, 0.3f, 0.0f, 0.2f }, -1, 55.0 },
  { "quantized, frozen", 2,
    { 0.5f, 12.0f, false, false, 0.1f, 0.9f, 0.6f, 0.5f }, 2000, 6.0 },
  { "glitch", 2,
    { 1.0f, 3.0f, false, true, 0.95f, 0.6f, 0.1f, 0.6f }, -1, 40.0 },
};

static uint8_t spectral_banks[2][kSpectralBufferSize];
static float fft_buffer[kFftSize];
static float ifft_buffer[kFftSize];
static PhaseVocoder phase_vocoder;

// Beads' port (CMSIS) and Clouds' build (ShyFFT) fed identical input and
// parameters, with the same random sequence.
double ReferenceSnr(const Scenario& scenario) {
  const size_t kBlockSize = 32;
  const size_t kNumBlocks = 4000;
  const size_t kSkip = 500;
  static float input[kNumBlocks * kBlockSize * 2];
  static float reference[kNumBlocks * kBlockSize * 2];
  noise_state = 7;
  for (size_t t = 0; t < kNumBlocks * kBlockSize; ++t) {
    FloatFrame frame;
    TestSignal(t, 32000.0f, &frame);
    input[2 * t] = frame.l;
    input[2 * t + 1] = frame.r;
  }

  clouds_reference::Settings s = scenario.settings;
  stmlib::Random::Seed(0x5eed);
  clouds_reference::Init(scenario.num_channels);
  for (size_t block = 0; block < kNumBlocks; ++block) {
    s.freeze = scenario.freeze_after >= 0 &&
        int(block) >= scenario.freeze_after;
    const size_t offset = block * kBlockSize * 2;
    clouds_reference::Process(
        s, &input[offset], &reference[offset], kBlockSize);
    clouds_reference::Buffer();
  }

  SpectralParameters p;
  p.position = s.position;
  p.pitch = s.pitch;
  p.gate = s.gate;
  p.spectral.quantization = s.quantization;
  p.spectral.refresh_rate = s.refresh_rate;
  p.spectral.phase_randomization = s.phase_randomization;
  p.spectral.warp = s.warp;
  memset(spectral_banks, 0, sizeof(spectral_banks));
  void* buffer[2] = { spectral_banks[0], spectral_banks[1] };
  size_t buffer_size[2] = { kSpectralBufferSize, kSpectralBufferSize };
  phase_vocoder.Init(
      buffer, buffer_size, fft_buffer, ifft_buffer,
      lut_sine_window_4096, kFftSize, scenario.num_channels, 16, 48000.0f);
  stmlib::Random::Seed(0x5eed);
  double power = 0.0;
  double error = 0.0;
  bool finite = true;
  for (size_t block = 0; block < kNumBlocks; ++block) {
    p.freeze = scenario.freeze_after >= 0 &&
        int(block) >= scenario.freeze_after;
    const size_t offset = block * kBlockSize * 2;
    FloatFrame out[kBlockSize];
    memset(out, 0, sizeof(out));  // Mono leaves R alone.
    phase_vocoder.Process(
        p, reinterpret_cast<const FloatFrame*>(&input[offset]), out,
        kBlockSize);
    phase_vocoder.Buffer();
    for (size_t i = 0; i < kBlockSize; ++i) {
      finite = finite && std::isfinite(out[i].l) && std::isfinite(out[i].r);
      if (block < kSkip) {
        continue;
      }
      for (int c = 0; c < scenario.num_channels; ++c) {
        const double expected = reference[offset + 2 * i + c];
        const double actual = c ? out[i].r : out[i].l;
        power += expected * expected;
        error += (actual - expected) * (actual - expected);
      }
    }
  }
  CHECK(finite);
  CHECK(power > 1.0);  // The reference is not silent.
  return error == 0.0 ? 200.0 : 10.0 * log10(power / error);
}

void TestCloudsReference() {
  test_checker.Start("TestCloudsReference");
  for (size_t i = 0; i < sizeof(kScenarios) / sizeof(kScenarios[0]); ++i) {
    const double snr = ReferenceSnr(kScenarios[i]);
    printf("Clouds reference, %s: %.1f dB\n", kScenarios[i].name, snr);
#ifdef USE_ARM_FFT
    CHECK(snr >= kScenarios[i].min_snr);
#else
    CHECK(snr == 200.0);  // Identical with the same FFT.
#endif  // USE_ARM_FFT
  }
}

static Processor processor;
static uint8_t banks[3][262144];
static uint16_t reverb[32768];

void InitProcessor(int quality, bool mono, bool spectral) {
  memset(static_cast<void*>(&processor), 0, sizeof(processor));
  memset(banks, 0xa5, sizeof(banks));
  memset(reverb, 0, sizeof(reverb));
  uint8_t* buffers[] = { banks[0], banks[1], banks[2] };
  processor.Init(buffers, reverb);
  processor.set_spectral(spectral);
  processor.Configure(Processor::Media(quality), mono);
}

void DefaultControls(Parameters* p, ModulatedParameter* density,
                     Processor::MixParameters* mix) {
  memset(p, 0, sizeof(*p));
  p->time.base = 0.3f;
  p->time.attenuverter = 0.2f;
  p->size.base = 0.7f;
  p->shape.base = 0.4f;
  p->shape.attenuverter = -0.3f;
  p->pitch.base = 7.0f;
  p->pitch.attenuverter = 0.1f;
  density->base = 0.7f;
  density->cv = 0.0f;
  mix->feedback = 0.3f;
  mix->dry_wet = 1.0f;
  mix->reverb_amount = 0.2f;
  mix->output_gate = false;
}

// Three seconds through the whole processor, frames computed as the main
// loop would after every block.
uint32_t RenderSpectral(int quality, bool mono, double* rms,
                        float diffusion, float size) {
  InitProcessor(quality, mono, true);
  processor.set_diffusion(diffusion);
  stmlib::Random::Seed(0x12345678);
  noise_state = 3;
  Parameters p;
  ModulatedParameter density;
  Processor::MixParameters mix;
  DefaultControls(&p, &density, &mix);
  p.size.base = size;
  mix.reverb_amount = mono ? 0.0f : mix.reverb_amount;  // Keeps L = R.
  const float sample_rate = processor.sample_rate();
  const size_t block_size = size_t(sample_rate) / 4000;
  const size_t num_blocks = 3 * 4000;
  uint32_t hash = 2166136261U;
  double energy = 0.0;
  size_t count = 0;
  bool finite = true;
  for (size_t block = 0; block < num_blocks; ++block) {
    FloatFrame in[24];
    FloatFrame out[24];
    bool freeze[24] = { };
    for (size_t i = 0; i < block_size; ++i) {
      TestSignal(block * block_size + i, sample_rate, &in[i]);
    }
    processor.Process(SEED_BUTTON_STATE_LOCKED, NULL, freeze,
        density, p, mix, in, out, block_size);
    processor.Buffer();
    for (size_t i = 0; i < block_size; ++i) {
      finite = finite && std::isfinite(out[i].l) && std::isfinite(out[i].r);
      if (mono) {
        finite = finite && out[i].l == out[i].r;
      }
    }
    if (block >= num_blocks / 2) {
      for (size_t i = 0; i < block_size; ++i) {
        energy += out[i].l * out[i].l + out[i].r * out[i].r;
        ++count;
      }
      const uint8_t* bytes = reinterpret_cast<const uint8_t*>(out);
      for (size_t i = 0; i < block_size * sizeof(FloatFrame); ++i) {
        hash = (hash ^ bytes[i]) * 16777619U;
      }
    }
  }
  CHECK(finite);
  *rms = sqrt(energy / double(2 * count));
  return hash;
}

#ifdef USE_ARM_FFT
void TestFftInit() {
  test_checker.Start("TestFftInit");
  InitProcessor(3, false, true);
  arm_rfft_fast_instance_f32 generic;
  CHECK(arm_rfft_fast_init_f32(&generic, kFftSize) == ARM_MATH_SUCCESS);
  for (size_t i = 0; i < 2; ++i) {
    const STFT& stft = processor.spectral_processor_.phase_vocoder_.stft_[i];
    const arm_rfft_fast_instance_f32& fft = *stft.fft_;
    CHECK(stft.fft_size_ == kFftSize);
    CHECK(fft.fftLenRFFT == generic.fftLenRFFT);
    CHECK(fft.pTwiddleRFFT == generic.pTwiddleRFFT);
    CHECK(fft.Sint.fftLen == generic.Sint.fftLen);
    CHECK(fft.Sint.pTwiddle == generic.Sint.pTwiddle);
    CHECK(fft.Sint.pBitRevTable == generic.Sint.pBitRevTable);
    CHECK(fft.Sint.bitRevLength == generic.Sint.bitRevLength);
  }
}
#endif  // USE_ARM_FFT

void TestSpectralInitGain() {
  test_checker.Start("TestSpectralInitGain");
  InitProcessor(3, false, false);
  CHECK(processor.spectral_processor_.wet_gain_ == 0.20f);
  processor.set_spectral(true);
  processor.Configure(Processor::MEDIA_DIGITAL, false);
  CHECK(processor.spectral_processor_.wet_gain_ == 0.20f);
}

void TestSpectralFreezeTime() {
  test_checker.Start("TestSpectralFreezeTime");
  for (int quality = 0; quality < 4; ++quality) {
    InitProcessor(quality, false, true);
    SpectralProcessor& spectral = processor.spectral_processor_;
    const int block_size = int(processor.sample_rate()) / 4000;
    FloatFrame in[12] = { };
    FloatFrame out[12];
    bool freeze[12] = { };
    Parameters parameters = { };
    ModulatedParameter density = { };
    Processor::MixParameters mix;
    DefaultControls(&parameters, &density, &mix);
    for (int phase = 0; phase < 2; ++phase) {
      std::fill(freeze, freeze + block_size, phase == 0);
      for (int block = 0; block < 8000; ++block) {
        spectral.Process(SEED_BUTTON_STATE_OFF, NULL, freeze,
            density, parameters, 0.0f, in, out, block_size);
        spectral.Buffer();
      }
      const float expected = phase == 0
          ? 1.0f - expf(-1.0f) : (1.0f - expf(-1.0f)) * expf(-1.0f);
      printf("Spectral q%d freeze phase %d envelope %.6f\n",
          quality, phase, spectral.freeze_lp_);
      CHECK(fabsf(spectral.freeze_lp_ - expected) < 0.001f);
    }
  }
}

void TestSpectralRender() {
  test_checker.Start("TestSpectralRender");
  for (int q = 0; q < 5; ++q) {
    const bool mono = q == 4;
    const int quality = mono ? 3 : q;
    double rms = 0.0;
    const uint32_t hash = RenderSpectral(quality, mono, &rms, 0.0f, 0.7f);
    double again_rms = 0.0;
    const uint32_t again = RenderSpectral(
        quality, mono, &again_rms, 0.0f, 0.7f);
    printf("Spectral q%d%s %08x RMS %.4f\n", quality, mono ? " mono" : "",
           hash, rms);
    CHECK(rms > 0.02 && rms < 1.0);
    CHECK(hash == again);
#ifndef GOLDEN_CAPTURE
    CHECK(hash == kSpectralHashes[q]);
#endif  // GOLDEN_CAPTURE
  }
}

void CheckSpectralFeedbackDecay(int quality, float density_base) {
  InitProcessor(quality, false, true);
  Parameters parameters = { };
  parameters.time.base = 0.0f;
  parameters.size.base = parameters.shape.base = 0.5f;
  ModulatedParameter density = { };
  density.base = density_base;
  Processor::MixParameters mix = { };
  mix.feedback = mix.dry_wet = 1.0f;
  const int rate = int(processor.sample_rate());
  const int size = rate / 4000;
  double energy = 0.0;
  for (int n = 0; n < 24 * rate; n += size) {
    FloatFrame in[12] = { };
    FloatFrame out[12];
    bool freeze[12] = { };
    if (n < 4 * rate) {
      for (int i = 0; i < size; ++i) {
        const double phase = 6.283185307179586 * (n + i) / rate;
        in[i].l = 0.65f * sin(109 * phase);
        in[i].r = 0.55f * sin(157 * phase + 0.3);
      }
    }
    processor.Process(SEED_BUTTON_STATE_OFF, NULL, freeze,
        density, parameters, mix, in, out, size);
    processor.Buffer();
    if (n >= 23 * rate) {
      for (int i = 0; i < size; ++i) {
        energy += out[i].l * out[i].l + out[i].r * out[i].r;
      }
    }
  }
  const double rms = sqrt(energy / (2 * rate));
  printf("Spectral q%d density %.2f maximum-feedback tail RMS %.6f\n",
      quality, density_base, rms);
  CHECK(rms < 0.001);
}

void TestSpectralFeedbackDecay() {
  test_checker.Start("TestSpectralFeedbackDecay");
  for (int quality = 0; quality < 4; ++quality) {
    CheckSpectralFeedbackDecay(quality, 0.5f);
    CheckSpectralFeedbackDecay(quality, 1.0f);
  }
}

void TestSpectralLevel() {
  test_checker.Start("TestSpectralLevel");
  for (int quality = 0; quality < 4; ++quality) {
    double energy[2] = { };
    for (int spectral = 0; spectral < 2; ++spectral) {
      InitProcessor(quality, false, spectral);
      stmlib::Random::Seed(0x5eed);
      Parameters parameters = { };
      parameters.time.base = parameters.size.base =
          parameters.shape.base = 0.5f;
      ModulatedParameter density = { };
      density.base = 0.5f;
      Processor::MixParameters mix = { };
      mix.feedback = mix.dry_wet = mix.reverb_amount = 0.5f;
      const int rate = int(processor.sample_rate());
      const int size = rate / 4000;
      for (int n = 0; n < 10 * rate; n += size) {
        FloatFrame in[12];
        FloatFrame out[12];
        bool freeze[12] = { };
        stmlib::GateFlags seed[12] = { };
        if (!spectral && n % (rate / 8) == 0) {
          seed[0] = stmlib::GATE_FLAG_RISING;
        }
        for (int i = 0; i < size; ++i) {
          const double phase = 6.283185307179586 * ((n + i) % rate) / rate;
          in[i].l = 0.01f * sin(109 * phase);
          in[i].r = 0.01f * sin(157 * phase);
        }
        processor.Process(SEED_BUTTON_STATE_OFF, spectral ? NULL : seed,
            freeze, density, parameters, mix, in, out, size);
        processor.Buffer();
        if (n >= 6 * rate) {
          for (int i = 0; i < size; ++i) {
            energy[spectral] += out[i].l * out[i].l + out[i].r * out[i].r;
          }
        }
      }
    }
    printf("Spectral q%d centred level relative to Granular %.2f dB\n",
        quality, 10.0 * log10(energy[1] / energy[0]));
    CHECK(energy[1] > 0.5 * energy[0] && energy[1] < 2.0 * energy[0]);
  }
}

// The diffuser and delay mode stay off: SIZE at its end is a warp.
void TestSpectralBypasses() {
  test_checker.Start("TestSpectralBypasses");
  double rms = 0.0;
  const uint32_t plain = RenderSpectral(3, false, &rms, 0.0f, 0.7f);
  CHECK(RenderSpectral(3, false, &rms, 1.0f, 0.7f) == plain);
  RenderSpectral(3, false, &rms, 0.0f, 1.0f);
  CHECK(processor.delay_mode_transition_ < 0.0f);
  CHECK(rms > 0.02);
}

// A frame's pitch holds its note across a midpoint until 1/16 of a step past
// it; a scale turned off and on again forgets it (#441).
void TestSpectralPitchHysteresis() {
  test_checker.Start("TestSpectralPitchHysteresis");
  InitProcessor(3, false, true);
  Parameters p;
  ModulatedParameter density;
  Processor::MixParameters mix;
  DefaultControls(&p, &density, &mix);
  p.pitch.attenuverter = 0.0f;
  processor.set_pitch_scale(PITCH_SCALE_CHROMATIC);
  const SpectralParameters& frame = processor.spectral_processor_.parameters_;
  // Chromatic, then Off and on again at the same pitch: a fresh note.
  const float pitches[5] = { 0.49f, 0.54f, 0.54f, 0.54f, 0.43f };
  const float notes[5] = { 0.0f, 0.0f, 0.54f, 1.0f, 0.0f };
  for (int i = 0; i < 5; ++i) {
    if (i == 2 || i == 3) {
      ForgetQuantizedNotes();  // As SysTick does when it publishes a scale.
    }
    processor.set_pitch_scale(i == 2 ? PITCH_SCALE_OFF : PITCH_SCALE_CHROMATIC);
    p.pitch.base = pitches[i];
    // Off for a single block between two frames is enough.
    const size_t blocks = i == 2 ? 1 : 200;
    for (size_t block = 0; block < blocks; ++block) {
      FloatFrame in[12];
      FloatFrame out[12];
      bool freeze[12] = { };
      for (size_t j = 0; j < 12; ++j) {
        TestSignal(block * 12 + j, 48000.0f, &in[j]);
      }
      processor.Process(SEED_BUTTON_STATE_LOCKED, NULL, freeze, density, p,
          mix, in, out, 12);
      processor.Buffer();
    }
    if (i != 2) {
      CHECK(fabsf(frame.pitch - notes[i]) < 1e-6f);
    }
  }
  // So does another scale for one block between two frames.
  const float steps[3] = { 0.49f, 0.54f, 0.54f };
  const PitchScale scales[3] = {
    PITCH_SCALE_CHROMATIC, PITCH_SCALE_MAJOR, PITCH_SCALE_CHROMATIC
  };
  for (int i = 0; i < 3; ++i) {
    if (i) {
      ForgetQuantizedNotes();
    }
    processor.set_pitch_scale(scales[i]);
    p.pitch.base = steps[i];
    const size_t blocks = i == 1 ? 1 : 200;
    for (size_t block = 0; block < blocks; ++block) {
      FloatFrame in[12];
      FloatFrame out[12];
      bool freeze[12] = { };
      for (size_t j = 0; j < 12; ++j) {
        TestSignal(block * 12 + j, 48000.0f, &in[j]);
      }
      processor.Process(SEED_BUTTON_STATE_LOCKED, NULL, freeze, density, p,
          mix, in, out, 12);
      processor.Buffer();
    }
  }
  CHECK(frame.pitch == 1.0f);
  processor.set_pitch_scale(PITCH_SCALE_OFF);
}

// Random values change only when a frame starts; knob values reach the
// frame's controls through Clouds' mapping and the pitch scale.
// Three seconds: one playing without FEEDBACK, then two frozen (or still
// playing) with it. Returns the last second. Path 0 is the plain block, 1 and
// 2 the option block with the reverb after and before DRY/WET.
std::vector<FloatFrame> RenderFrozenFeedback(int path, bool spectral,
    bool hold, float feedback, float reverb_amount, float freeze_lp) {
  InitProcessor(3, false, spectral);
  processor.set_gentle_mix(path == 1);
  processor.set_reverb_on_grains(path == 2);
  processor.spectral_processor_.freeze_lp_ = freeze_lp;
  stmlib::Random::Seed(0x12345678);
  noise_state = 3;
  Parameters p;
  ModulatedParameter density;
  Processor::MixParameters mix;
  DefaultControls(&p, &density, &mix);
  mix.reverb_amount = reverb_amount;
  std::vector<FloatFrame> tail;
  for (size_t block = 0; block < 3 * 4000; ++block) {
    FloatFrame in[12];
    FloatFrame out[12];
    bool freeze[12];
    for (size_t i = 0; i < 12; ++i) {
      TestSignal(block * 12 + i, 48000.0f, &in[i]);
      freeze[i] = hold && block >= 4000;
    }
    mix.feedback = block < 4000 ? 0.0f : feedback;
    processor.Process(SEED_BUTTON_STATE_LOCKED, NULL, freeze,
        density, p, mix, in, out, 12);
    processor.Buffer();
    if (block >= 2 * 4000) {
      tail.insert(tail.end(), out, out + 12);
    }
  }
  return tail;
}

double Difference(const std::vector<FloatFrame>& a,
                  const std::vector<FloatFrame>& b) {
  double energy = 0.0;
  for (size_t i = 0; i < a.size(); ++i) {
    energy += (a[i].l - b[i].l) * (a[i].l - b[i].l);
    energy += (a[i].r - b[i].r) * (a[i].r - b[i].r);
  }
  return sqrt(energy / double(2 * a.size()));
}

uint32_t HashFrames(const std::vector<FloatFrame>& frames) {
  const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&frames[0]);
  uint32_t hash = 2166136261U;
  for (size_t i = 0; i < frames.size() * sizeof(FloatFrame); ++i) {
    hash = (hash ^ bytes[i]) * 16777619U;
  }
  return hash;
}

// As on Clouds, a frozen spectrum's FEEDBACK raises the reverb send.
void TestSpectralFrozenFeedback() {
  test_checker.Start("TestSpectralFrozenFeedback");
  // FEEDBACK up without FREEZE, as before the frozen term.
  const uint32_t kUnfrozenHashes[3] = {
      0x46ad5c79, 0x46ad5c79, 0x49664c32 };
  for (int path = 0; path < 3; ++path) {
    const double wash = Difference(
        RenderFrozenFeedback(path, true, true, 1.0f, 0.2f, 0.0f),
        RenderFrozenFeedback(path, true, true, 0.0f, 0.2f, 0.0f));
    // REVERB at maximum leaves no more to send.
    const double full = Difference(
        RenderFrozenFeedback(path, true, true, 1.0f, 1.0f, 0.0f),
        RenderFrozenFeedback(path, true, true, 0.0f, 1.0f, 0.0f));
    const uint32_t unfrozen = HashFrames(
        RenderFrozenFeedback(path, true, false, 1.0f, 0.2f, 0.0f));
    // Granular ignores a spectrum left frozen.
    const double granular = Difference(
        RenderFrozenFeedback(path, false, true, 1.0f, 0.2f, 1.0f),
        RenderFrozenFeedback(path, false, true, 1.0f, 0.2f, 0.0f));
    printf("Frozen FEEDBACK path %d: wash %.4f, full REVERB %.6f, "
        "unfrozen %08x, granular %.6f\n", path, wash, full, unfrozen,
        granular);
    CHECK(wash > 0.01);
    CHECK(full == 0.0);
    CHECK(unfrozen == kUnfrozenHashes[path]);
    CHECK(granular == 0.0);
  }
}

// The tank takes a new decay in one sample, so while the frozen FEEDBACK
// moves it, the change from one sample to the next is bounded: 0.002 at
// 48 kHz, and the same per second at the other rates, 0.002 * 48 / 24 = 0.004
// at 24 kHz and 0.002 * 48 / 32 = 0.003 at 32 kHz (0.018 in one step from
// REVERB 0.99 without the ramp). A small move, under 0.002 even in one step,
// must still be spread over its block of 6, 8 or 12 samples: the bound
// divided by the block. A REVERB move with FREEZE off is spread the same way:
// no sample takes more than its share of the block's change.
void TestSpectralFrozenFeedbackStep() {
  test_checker.Start("TestSpectralFrozenFeedbackStep");
  {
    // The decay is read before the first render sets it.
    Reverb fresh;
    memset(static_cast<void*>(&fresh), 0xff, sizeof(fresh));
    fresh.Init(reverb, 48000.0f);
    CHECK(fresh.reverb_time_ == 0.0f);
    CHECK(fresh.largest_step_ == 0.0f && fresh.last_decay_ == 0.0f);
  }
  // Five FEEDBACK moves while frozen, then REVERB up and down unfrozen.
  const float kReverb[7] = { 0.2f, 0.2f, 0.99f, 0.99f, 0.99f, 0.2f, 1.0f };
  const float kReverbTo[7] = { 0.2f, 0.2f, 0.99f, 0.99f, 0.99f, 1.0f, 0.2f };
  const float kFrom[7] = { 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f };
  const float kTo[7] = { 1.0f, 0.0f, 1.0f, 0.0f, 0.05f, 0.0f, 0.0f };
  const int kMedia[3] = { Processor::MEDIA_DIRTY_TAPE,
      Processor::MEDIA_VINTAGE_DIGITAL, Processor::MEDIA_DIGITAL };
  const int kRate[3] = { 24000, 32000, 48000 };
  for (int i = 0; i < 7 * 3 * 5 * 3; ++i) {
    const int move = i % 7;
    const int path = (i / 7) % 3;
    // The four characters, then Bloom with Full wet.
    const bool full_wet = (i / 21) % 5 == 4;
    const uint8_t character = full_wet ? REVERB_BLOOM : (i / 21) % 5;
    const bool knob = move >= 5;
    const int rate = kRate[i / 105];
    // A block lasts 250 us.
    const size_t size = rate / 4000;
    const bool small = move == 4;
    const float limit = 0.002f * 48000.0f / float(rate) /
        (small ? float(size) : 1.0f);
    InitProcessor(kMedia[i / 105], false, true);
    Reverb::set_full_wet(full_wet);
    CHECK(int(processor.sample_rate()) == rate);
    processor.set_gentle_mix(path == 1);
    processor.set_reverb_on_grains(path == 2);
    processor.SetReverbCharacter(character);
    // Plate and Bloom have their own entry, as in the firmware.
    const bool extended = character >= REVERB_PLATE;
    stmlib::Random::Seed(0x12345678);
    noise_state = 3;
    Parameters p;
    ModulatedParameter density;
    Processor::MixParameters mix;
    DefaultControls(&p, &density, &mix);
    mix.reverb_amount = kReverb[move];
    // Settled, then one move of FEEDBACK.
    mix.feedback = kFrom[move];
    FloatFrame in[12];
    FloatFrame out[12];
    bool freeze[12];
    std::fill(&freeze[0], &freeze[12], !knob);
    float before = 0.0f;
    for (size_t block = 0; block < 3000; ++block) {
      for (size_t j = 0; j < size; ++j) {
        TestSignal(block * size + j, float(rate), &in[j]);
      }
      if (block == 0 && !knob) {
        // The freeze envelope takes several seconds.
        processor.spectral_processor_.freeze_lp_ = 1.0f;
      }
      if (block == 2000) {
        before = processor.reverb_.reverb_time_;
        processor.reverb_.largest_step_ = 0.0f;
        mix.feedback = kTo[move];
        mix.reverb_amount = kReverbTo[move];
      }
      if (extended) {
        processor.ProcessCharacter(false, false, SEED_BUTTON_STATE_LOCKED,
            NULL, freeze, density, p, mix, in, out, size);
      } else {
        processor.Process(SEED_BUTTON_STATE_LOCKED, NULL, freeze,
            density, p, mix, in, out, size);
      }
      processor.Buffer();
      if (block == 2000 && knob) {
        // The move arrives within its block.
        CHECK(fabsf(processor.reverb_.last_decay_
            - processor.reverb_.reverb_time_) < 1e-5f);
      }
    }
    const float after = processor.reverb_.reverb_time_;
    if (knob) {
      printf("Unfrozen REVERB %.2f to %.2f at %d kHz, path %d character %d "
          "full %d: largest step %.5f\n", kReverb[move], kReverbTo[move],
          rate / 1000, path, int(character), int(full_wet),
          processor.reverb_.largest_step_);
      CHECK(fabsf(after - before) > 0.4f);
      CHECK(processor.reverb_.largest_step_
          < 1.01f * fabsf(after - before) / float(size));
      continue;
    }
    printf("Frozen FEEDBACK %.2f to %.2f at %d kHz, path %d character %d, "
        "REVERB %.2f: decay %.4f to %.4f, largest step %.5f\n", kFrom[move],
        kTo[move], rate / 1000, path, int(character), kReverb[move],
        before, after, processor.reverb_.largest_step_);
    CHECK(kTo[move] > kFrom[move] ? after > before : after < before);
    CHECK(processor.reverb_.largest_step_ < limit);
  }
  Reverb::set_full_wet(false);
}

// After FREEZE is released the boost fades with the two-second envelope.
void TestSpectralFrozenFeedbackRelease() {
  test_checker.Start("TestSpectralFrozenFeedbackRelease");
  // Seconds after release, and the send then: 0.2 + exp(-t / 2).
  const size_t kBlocks[3] = { 4000, 4 * 4000, 12 * 4000 };
  const float kSend[3] = { 0.807f, 0.335f, 0.202f };
  const float kReverb[2] = { 0.2f, 0.99f };
  for (int r = 0; r < 2; ++r) {
    InitProcessor(Processor::MEDIA_DIGITAL, false, true);
    Parameters p;
    ModulatedParameter density;
    Processor::MixParameters mix;
    DefaultControls(&p, &density, &mix);
    mix.reverb_amount = kReverb[r];
    mix.feedback = 1.0f;
    FloatFrame in[12];
    FloatFrame out[12];
    bool freeze[12];
    memset(in, 0, sizeof(in));
    processor.spectral_processor_.freeze_lp_ = 1.0f;
    int i = 0;
    // Half a second held, then 20 seconds of the released tail.
    const size_t kHeld = 2000;
    for (size_t block = 0; block < kHeld + 20 * 4000; ++block) {
      std::fill(&freeze[0], &freeze[12], block < kHeld);
      if (block == kHeld) {
        processor.reverb_.largest_step_ = 0.0f;
      }
      processor.Process(SEED_BUTTON_STATE_LOCKED, NULL, freeze,
          density, p, mix, in, out, 12);
      processor.Buffer();
      if (r == 0 && i < 3 && block + 1 == kHeld + kBlocks[i]) {
        const float expected = 0.3f + 0.6f * kSend[i] * kSend[i] * kSend[i];
        printf("Released FREEZE after %d blocks: decay %.4f, expected %.4f\n",
            int(kBlocks[i]), processor.reverb_.reverb_time_, expected);
        CHECK(fabsf(processor.reverb_.reverb_time_ - expected) < 0.01f);
        ++i;
      }
    }
    // Every sample of the tail, its end included.
    printf("REVERB %.2f: largest step of the released tail %.7f\n",
        kReverb[r], processor.reverb_.largest_step_);
    CHECK(processor.reverb_.largest_step_ < 5e-5f);
    CHECK(fabsf(processor.reverb_.reverb_time_
        - (0.3f + 0.6f * kReverb[r] * kReverb[r] * kReverb[r])) < 0.001f);
  }
}

void TestFrameControls() {
  test_checker.Start("TestFrameControls");
  InitProcessor(3, false, true);
  stmlib::Random::Seed(1);
  Parameters p;
  ModulatedParameter density;
  Processor::MixParameters mix;
  DefaultControls(&p, &density, &mix);
  p.time.attenuverter = 0.8f;
  p.pitch.base = 0.4f;
  p.pitch.attenuverter = 0.0f;
  density.base = 1.0f;
  const SpectralParameters& frame = processor.spectral_processor_.parameters_;
  int changes = 0;
  int last_change = -1000;
  float position = -1.0f;
  for (size_t block = 0; block < 400; ++block) {
    FloatFrame in[12];
    FloatFrame out[12];
    bool freeze[12] = { };
    freeze[5] = block == 300;
    for (size_t i = 0; i < 12; ++i) {
      TestSignal(block * 12 + i, 48000.0f, &in[i]);
    }
    processor.set_pitch_scale(block < 200 ? PITCH_SCALE_OFF
                                          : PITCH_SCALE_CHROMATIC);
    processor.Process(block == 100 ? SEED_BUTTON_STATE_ON
                                   : SEED_BUTTON_STATE_LOCKED,
        NULL, freeze, density, p, mix, in, out, 12);
    processor.Buffer();
    if (frame.position != position) {
      // A hop is 85.3 blocks of 12 samples.
      CHECK(int(block) - last_change >= 85);
      last_change = int(block);
      position = frame.position;
      ++changes;
    }
    CHECK(frame.gate == (block == 100));
    CHECK(frame.freeze == (block == 300));
    // The scale applies from the first frame after it changes (block 255).
    if (block < 255) {
      CHECK(fabsf(frame.pitch - 0.4f) < 1e-6f);
    } else {
      CHECK(frame.pitch == 0.0f);
    }
  }
  // 4800 samples, 1024-sample hops.
  printf("Frame draws: %d\n", changes);
  CHECK(changes == 5);
  CHECK(fabsf(frame.spectral.refresh_rate - 1.0f) < 1e-6f);
  CHECK(fabsf(frame.spectral.phase_randomization - 1.0f) < 1e-6f);
  CHECK(fabsf(frame.spectral.warp - (4.0f * 0.008f + 0.5f)) < 1e-5f);
}

// Each engine change clears the recording it takes over.
void TestEngineBuffers() {
  test_checker.Start("TestEngineBuffers");
  InitProcessor(3, false, false);
  for (int bank = 0; bank < 3; ++bank) {
    bool clear = true;
    for (size_t i = 0; i < sizeof(banks[bank]) && clear; ++i) {
      clear = banks[bank][i] == 0;
    }
    CHECK(clear || bank == 2);
  }
  memset(banks, 0x5a, sizeof(banks));
  processor.set_spectral(true);
  processor.Configure(Processor::MEDIA_DIGITAL, false);
  bool clear = true;
  for (int bank = 0; bank < 2; ++bank) {
    for (size_t i = 0; i < sizeof(banks[bank]); ++i) {
      clear = clear && banks[bank][i] == 0;
    }
  }
  CHECK(clear);
  double rms = 0.0;
  RenderSpectral(3, false, &rms, 0.0f, 0.7f);
  memset(banks, 0x5a, sizeof(banks));
  processor.set_spectral(false);
  processor.Configure(Processor::MEDIA_DIGITAL, false);
  clear = true;
  for (int bank = 0; bank < 2; ++bank) {
    for (size_t i = 0; i < 200000; ++i) {
      clear = clear && banks[bank][i] == 0;
    }
  }
  CHECK(clear);
}

// A stalled main loop (a flash erase) loses the frames whose input has been
// overwritten: the next call computes only the newest one. Attacks stay off.
void TestStalledFrames() {
  test_checker.Start("TestStalledFrames");
  InitProcessor(3, false, true);
  Parameters p;
  ModulatedParameter density;
  Processor::MixParameters mix;
  DefaultControls(&p, &density, &mix);
  // The spectral engine alone: no dry signal, reverb or feedback.
  mix.feedback = 0.0f;
  mix.dry_wet = 1.0f;
  mix.reverb_amount = 0.0f;
  CHECK(!processor.attack_recording());
  const STFT& stft = processor.spectral_processor_.phase_vocoder_.stft_[0];
  double replay = 0.0;
  double after = 0.0;
  for (size_t block = 0; block < 2000; ++block) {
    FloatFrame in[12];
    FloatFrame out[12];
    bool freeze[12] = { };
    for (size_t i = 0; i < 12; ++i) {
      TestSignal(block * 12 + i, 48000.0f, &in[i]);
    }
    processor.Process(SEED_BUTTON_STATE_LOCKED, NULL, freeze, density, p,
        mix, in, out, 12);
    // No frames from block 500 to 1000: about six hops.
    if (block < 500 || block >= 1000) {
      processor.Buffer();
      CHECK(stft.ready_ == stft.done_);
    }
    for (size_t i = 0; i < 12; ++i) {
      CHECK(std::isfinite(out[i].l) && std::isfinite(out[i].r));
      const double e = out[i].l * out[i].l + out[i].r * out[i].r;
      // A full ring (5120 samples) after the stall begins, nothing old
      // plays again; frames resume afterwards.
      if (block >= 940 && block < 1000) {
        replay += e;
      }
      if (block >= 1200) {
        after += e;
      }
    }
  }
  printf("Stall: replay %.3g, after %.3g\n", replay, after);
  CHECK(replay < 1e-9);
  CHECK(after > 1.0);
  // The counters wrap.
  for (int i = 0; i < 2; ++i) {
    STFT& s = processor.spectral_processor_.phase_vocoder_.stft_[i];
    s.done_ = size_t(-2);
    s.ready_ = size_t(1);
  }
  processor.Buffer();
  for (int i = 0; i < 2; ++i) {
    const STFT& s = processor.spectral_processor_.phase_vocoder_.stft_[i];
    CHECK(s.ready_ == s.done_);
  }
}

// The interrupt readies a frozen hop between the left and right frames of
// the hop before: both channels still transform that hop with its own
// controls, then freeze together (#480). A centred source stays centred,
// and the frozen spectrum plays on once the input stops.
void TestTornFreeze() {
  test_checker.Start("TestTornFreeze");
  InitProcessor(3, false, true);
  Parameters p;
  ModulatedParameter density;
  Processor::MixParameters mix;
  DefaultControls(&p, &density, &mix);
  mix.feedback = 0.0f;
  mix.reverb_amount = 0.0f;
  SpectralParameters& live = processor.spectral_processor_.parameters_;
  STFT* stft = processor.spectral_processor_.phase_vocoder_.stft_;
  bool frozen = false;
  double l = 0.0, r = 0.0, difference = 0.0;
  for (size_t block = 0; block < 6000; ++block) {
    FloatFrame in[12];
    FloatFrame out[12];
    bool freeze[12];
    for (size_t i = 0; i < 12; ++i) {
      TestSignal(block * 12 + i, 48000.0f, &in[i]);
      in[i].r = in[i].l = frozen ? 0.0f : in[i].l;
      freeze[i] = frozen;
    }
    processor.Process(SEED_BUTTON_STATE_LOCKED, NULL, freeze, density, p,
        mix, in, out, 12);
    if (!frozen && block >= 2000 && stft[0].ready_ != stft[0].done_) {
      const size_t ready = stft[0].ready();
      stft[0].Buffer(ready);
      frozen = true;
      std::fill(freeze, freeze + 12, true);
      std::fill(in, in + 12, FloatFrame());
      for (int i = 0; i < 1000 && stft[0].ready() == ready; ++i) {
        processor.Process(SEED_BUTTON_STATE_LOCKED, NULL, freeze, density, p,
            mix, in, out, 12);
      }
      CHECK(stft[0].ready() == ready + 1);
      CHECK(live.freeze);
      stft[1].Buffer(ready);
    }
    processor.Buffer();
    for (size_t i = 0; frozen && block >= 3000 && i < 12; ++i) {
      l += out[i].l * out[i].l;
      r += out[i].r * out[i].r;
      difference += (out[i].l - out[i].r) * (out[i].l - out[i].r);
    }
  }
  const double imbalance = 10.0 * log10(l / r);
  const double decorrelation = 10.0 * log10(difference / (l + r));
  printf("Torn freeze: L/R %.3f dB, difference %.1f dB\n",
      imbalance, decorrelation);
  CHECK(l > 1.0 && fabs(imbalance) < 0.1);
  CHECK(decorrelation < -10.0);
}

int main(int argc, char** argv) {
  setbuf(stdout, NULL);
  const HostTest tests[] = {
#ifdef USE_ARM_FFT
    { "TestFftConventions", TestFftConventions },
    { "TestFftInit", TestFftInit },
    { "TestCloudsReference", TestCloudsReference },
    { "TestSpectralInitGain", TestSpectralInitGain },
    { "TestSpectralFreezeTime", TestSpectralFreezeTime },
    { "TestSpectralRender", TestSpectralRender },
    { "TestSpectralFeedbackDecay", TestSpectralFeedbackDecay },
    { "TestSpectralLevel", TestSpectralLevel },
    { "TestSpectralBypasses", TestSpectralBypasses },
    { "TestSpectralFrozenFeedback", TestSpectralFrozenFeedback },
    { "TestSpectralFrozenFeedbackStep", TestSpectralFrozenFeedbackStep },
    { "TestSpectralFrozenFeedbackRelease", TestSpectralFrozenFeedbackRelease },
    { "TestFrameControls", TestFrameControls },
    { "TestSpectralPitchHysteresis", TestSpectralPitchHysteresis },
    { "TestEngineBuffers", TestEngineBuffers },
    { "TestStalledFrames", TestStalledFrames },
    { "TestTornFreeze", TestTornFreeze },
#else
    { "TestCloudsReference", TestCloudsReference },
#endif  // USE_ARM_FFT
  };
  const int result = RunHostTests(argc, argv, tests,
      sizeof(tests) / sizeof(tests[0]));
  return result ? result : (test_checker.failures() ? 1 : 0);
}
