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
// Clouds' phase vocoder as a Beads engine.

#include "beads/dsp/spectral_processor.h"

#include <algorithm>

#include "stmlib/dsp/dsp.h"

#include "beads/resources.h"

namespace beads {

using namespace std;
using namespace stmlib;

const int kSpectralHopSize = kMaxFftSize / 4;
const float kSpectralFeedbackLevel = 0.24f;

void SpectralProcessor::Init(uint8_t* buffers[]) {
  buffers_[0] = buffers[0];
  buffers_[1] = buffers[1];
  pitch_scale_ = PITCH_SCALE_OFF;
  pitch_quantizer_.Init();
  Reset(48000.0f, 1, false, kSpectralWetGain);
}

void SpectralProcessor::Reset(
    float sample_rate,
    int ratio,
    bool mono,
    float wet_gain) {
  ratio_ = ratio;
  mono_ = mono;
  sample_rate_ = sample_rate;
  wet_gain_ = wet_gain;

  // As on Clouds, the spectral data replaces the recording.
  fill(&buffers_[0][0], &buffers_[0][kSpectralBufferSize], 0);
  fill(&buffers_[1][0], &buffers_[1][kSpectralBufferSize], 0);
  void* buffer[2] = { buffers_[0], buffers_[1] };
  size_t buffer_size[2] = { kSpectralBufferSize, kSpectralBufferSize };
  phase_vocoder_.Init(
      buffer, buffer_size,
      fft_buffer_, ifft_buffer_,
      lut_sine_window_4096, kMaxFftSize,
      mono ? 1 : 2, 16, sample_rate);
  draw_counter_ = 0;
  parameters_.position = 0.0f;
  parameters_.pitch = 0.0f;
  parameters_.freeze = false;
  parameters_.gate = false;
  parameters_.spectral.quantization = 0.5f;
  parameters_.spectral.refresh_rate = 0.5f;
  parameters_.spectral.phase_randomization = 0.0f;
  parameters_.spectral.warp = 0.5f;

  feedback_ = 0.0f;
  freeze_lp_ = 0.0f;
  feedback_return_gain_ = 1.0f;
  for (size_t i = 0; i < kMaxSpectralBlockSize; ++i) {
    feedback_buffer_[i].l = feedback_buffer_[i].r = 0.0f;
  }
  for (int i = 0; i < 2; ++i) {
    dc_blocker_[i].Init();
    src_down_[i].Init();
    src_up_[i].Init();
  }
  input_limiter_.Init(1.0f / sample_rate, 0.95f);
}

void SpectralProcessor::Process(
    SeedButtonState seed_button_state,
    const GateFlags* seed_input,
    const bool* freeze,
    const ModulatedParameter& density,
    const Parameters& parameters,
    float feedback,
    const FloatFrame* in,
    FloatFrame* out,
    size_t size) {
  bool freeze_block = false;
  bool gate = seed_button_state == SEED_BUTTON_STATE_ON;
  for (size_t i = 0; i < size; ++i) {
    freeze_block |= freeze[i];
    if (seed_input) {
      gate |= seed_input[i] & GATE_FLAG_HIGH;
    }
  }
  parameters_.freeze = freeze_block;
  parameters_.gate = gate;
  // Any block with the scale off, even between frames, forgets the note.
  if (pitch_scale_ == PITCH_SCALE_OFF) {
    pitch_quantizer_.Reset();
  }

  // The attenurandomizers draw once per frame.
  const size_t d_size = size / size_t(ratio_);
  draw_counter_ -= int(d_size);
  if (draw_counter_ <= 0) {
    draw_counter_ += kSpectralHopSize;
    DrawParameters(density, parameters);
  }

  if (ratio_ == 1) {
    ProcessInternal(feedback, in, out, size);
    return;
  }

  FloatFrame d_in[kMaxSpectralBlockSize];
  FloatFrame d_out[kMaxSpectralBlockSize];
  float downsampled[kMaxSpectralBlockSize];
  float upsampled[kMaxSpectralBlockSize * 2];
  for (size_t channel = 0; channel < 2; ++channel) {
    for (size_t i = 0; i < size; ++i) {
      upsampled[i] = *(&(in[i].l) + channel);
    }
    src_down_[channel].Process(upsampled, downsampled, size);
    for (size_t i = 0; i < d_size; ++i) {
      *(&(d_in[i].l) + channel) = downsampled[i];
    }
  }

  ProcessInternal(feedback, d_in, d_out, d_size);

  for (size_t channel = 0; channel < 2; ++channel) {
    for (size_t i = 0; i < d_size; ++i) {
      downsampled[i] = *(&(d_out[i].l) + channel);
    }
    src_up_[channel].Process(downsampled, upsampled, d_size);
    for (size_t i = 0; i < size; ++i) {
      *(&(out[i].l) + channel) = upsampled[i];
    }
  }
}

void SpectralProcessor::DrawParameters(
    const ModulatedParameter& density,
    const Parameters& parameters) {
  parameters_.position = parameters.time.value();
  float pitch = parameters.pitch.value(NULL, 0, 24.0f, false);
  if (pitch_scale_ != PITCH_SCALE_OFF) {
    pitch = pitch_quantizer_.Process(pitch, pitch_scale_);
  }
  parameters_.pitch = pitch;

  // Clouds' spectral mapping: SHAPE stands for TEXTURE.
  parameters_.spectral.quantization = parameters.shape.value();
  const float d = density.value();
  parameters_.spectral.refresh_rate = 0.01f + 0.99f * d;
  // Compensate for magnitude accumulation and downward bin summing.
  const float accumulation =
      1.4f * max(0.0f, parameters_.spectral.refresh_rate - 0.75f);
  feedback_return_gain_ = min(1.0f, SemitonesToRatio(pitch)) *
      (0.5f - accumulation) / (0.5f + 2.0f * accumulation * accumulation);
  const float warp = parameters.size.value() - 0.5f;
  parameters_.spectral.warp = 4.0f * warp * warp * warp + 0.5f;

  float randomization = d - 0.5f;
  randomization *= randomization * 4.2f;
  randomization -= 0.05f;
  CONSTRAIN(randomization, 0.0f, 1.0f);
  parameters_.spectral.phase_randomization = randomization;
}

void SpectralProcessor::ProcessInternal(
    float feedback,
    const FloatFrame* in,
    FloatFrame* out,
    size_t size) {
  ParameterInterpolator feedback_modulation(&feedback_, feedback, size);
  const float cutoff = (20.0f + 100.0f * feedback * feedback) / sample_rate_;
  dc_blocker_[0].set_f_q<FREQUENCY_FAST>(cutoff, 1.0f);
  dc_blocker_[1].set(dc_blocker_[0]);
  const float frozen = parameters_.freeze ? 1.0f : 0.0f;
  // Clouds applies 0.0005 at 1 kHz for a roughly two-second time constant.
  const float freeze_coefficient = 0.5f / sample_rate_;
  const float feedback_gain =
      1.4f * kSpectralFeedbackLevel * feedback_return_gain_;

  // Clouds' feedback law uses the previous wet block.
  FloatFrame s[kMaxSpectralBlockSize];
  for (size_t i = 0; i < size; ++i) {
    ONE_POLE(freeze_lp_, frozen, freeze_coefficient);
    const float fb = feedback_modulation.Next() * (1.0f - freeze_lp_);
    const float gain = feedback_gain * fb;
    const float left =
        dc_blocker_[0].Process<FILTER_MODE_HIGH_PASS>(feedback_buffer_[i].l);
    const float right =
        dc_blocker_[1].Process<FILTER_MODE_HIGH_PASS>(feedback_buffer_[i].r);
    FloatFrame input = in[i];
    if (mono_) {
      input.l = input.r = 0.5f * (input.l + input.r);
    }
    FloatFrame x = input;
    x.l += fb * (SoftLimit(input.l + gain * left) - input.l);
    x.r += fb * (SoftLimit(input.r + gain * right) - input.r);
    input_limiter_.Process(&x, 1);
    s[i] = x;
  }

  phase_vocoder_.Process(parameters_, s, out, size);
  for (size_t i = 0; i < size; ++i) {
    out[i].r = mono_ ? out[i].l : out[i].r;
    feedback_buffer_[i] = out[i];
    out[i].l *= wet_gain_;
    out[i].r *= wet_gain_;
  }
}

}  // namespace beads
