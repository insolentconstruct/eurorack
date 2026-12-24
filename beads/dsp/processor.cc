// Copyright 2017 Emilie Gillet.
//
// Author: Emilie Gillet (emilie.o.gillet@gmail.com)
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
// The whole FX chain.

#include "beads/dsp/processor.h"

#include <algorithm>

#include "beads/dsp/mu_law.h"

#include "beads/dsp/fx/reverb_decay_render.h"

namespace beads {

using namespace std;
using namespace stmlib;

#if !defined(BEADS_FIXED_REVERB_DECAY) && !defined(BEADS_EXTENDED_REVERB)
void Processor::Init(
    uint8_t* buffers[],
    uint16_t* reverb_buffer) {
  options_ = 0;
  resonator_reset_pending_ = false;
  resonator_quantizer_.Init();
  suspended_ = false;
  time_scan_.Init();
  attack_input_.Init();
  attack_trigger_ = false;
  clouds_style_ = false;
  evolving_feedback_ = false;
  diffusion_ = 0.0f;
  diffuser_.set_amount(diffusion_);
  output_limiter_mode_ = OUTPUT_LIMITER_STOCK;
  processor_digital_.Init(48000.0f, buffers);
  processor_vintage_digital_.Init(32000.0f, buffers);
  processor_clean_tape_.Init(24000.0f, buffers);
  processor_dirty_tape_.Init(24000.0f, buffers);
  spectral_processor_.Init(buffers);
  spectral_ = false;
  
  dry_ = 0.0f;
  wet_ = 0.0f;
  
  reverb_.Init(reverb_buffer, 48000.0f);
  reverb_character_.Init(REVERB_STOCK, 48000.0f);
#ifdef ENABLE_HARDWARE_24K
  wow_and_flutter_.Init(24000.0f);
  wow_and_flutter_.set_lp(0.95f);
#else
  wow_and_flutter_.Init(48000.0f);
  wow_and_flutter_.set_lp(0.6f);
#endif  // ENABLE_HARDWARE_24K

  Configure(MEDIA_DIGITAL, false);
  
  // Used for the timing of the delay to granular transition.
  delay_mode_transition_ = -kDelayModeTransitionTime;
  delay_mode_ = DELAY_MODE_AUTO;
}

void Processor::SetCloudsStyle(bool clouds) {
  clouds_style_ = clouds;
  diffuser_.Init(diffuser_buffer_);
  reverb_.Reset(sample_rate(), true);
}

void Processor::Configure(Media media, bool mono) {
  attack_input_.Reset();
  diffuser_.Init(diffuser_buffer_);
  feedback_diffuser_.Init();
  media_ = media;
  mono_ = mono;
  
  int max_delay = 0;

  switch (media_) {
    case MEDIA_DIGITAL:
      processor_digital_.Reset();
      max_delay = processor_digital_.max_delay_times_ratio();
      break;
    case MEDIA_VINTAGE_DIGITAL:
      processor_vintage_digital_.Reset();
      max_delay = processor_vintage_digital_.max_delay_times_ratio();
      break;
    case MEDIA_CLEAN_TAPE:
      processor_clean_tape_.Reset();
      max_delay = processor_clean_tape_.max_delay_times_ratio();
      break;
    case MEDIA_DIRTY_TAPE:
      processor_dirty_tape_.Reset();
      max_delay = processor_dirty_tape_.max_delay_times_ratio();
      break;
  }
  
  float sr = sample_rate();
  if (spectral_) {
    spectral_processor_.Reset(
        sr / float(ratio()), ratio(), mono, kSpectralWetGain);
    delay_mode_transition_ = -kDelayModeTransitionTime;
  }
  pre_reverb_limiter_.Init(1.0f / (sr * 4.0f), 0.9f);
  output_limiter_.Init(1.0f / (sr * 6.0f), 0.9f);
  trigger_generator_.Init(sr);
  delay_controller_.Init(sr, max_delay * (mono ? 2 : 1));
  reverb_.Reset(sr);
  // The resonator restarts from silence, also at the same rate (#474).
  resonator_sample_rate_ = resonator_loop_feedback_ = 0.0f;
}
#endif  // BEADS_FIXED_REVERB_DECAY || BEADS_EXTENDED_REVERB

#ifdef BEADS_EXTENDED_REVERB
/* static */
float Processor::SampleRate(Media media) {
#ifdef ENABLE_HARDWARE_24K
  if (media == MEDIA_DIRTY_TAPE) {
    return 24000.0f;
  }
#endif  // ENABLE_HARDWARE_24K
  return media == MEDIA_VINTAGE_DIGITAL ? 32000.0f : 48000.0f;
}

void Processor::SetReverbCharacter(uint8_t character) {
  if (sample_rate() == 48000.0f &&
      (options_ & kResonatorFlags) == kResonatorFlags &&
      (character == REVERB_BLOOM) !=
          (reverb_character_.character == REVERB_BLOOM)) {
    resonator_sample_rate_ = resonator_loop_feedback_ = 0.0f;
  }
  reverb_character_.Init(character, sample_rate());
  SetCloudsStyle(character == REVERB_CLOUDS);
}

void Processor::ProcessCharacter(
    bool manual_delay, bool delay_requested,
#else
void Processor::BEADS_DECAY_RENDER(Process)(
    SeedButtonState seed_button_state,
    const stmlib::GateFlags* seed_input,
    const bool* freeze,
    const ModulatedParameter& density,
    const Parameters& parameters,
    const MixParameters& mix_parameters,
    const FloatFrame* in,
    FloatFrame* out,
    size_t size) {
  BEADS_DECAY_RENDER(ProcessBlock)<false>(false, seed_button_state,
      seed_input, freeze, density, parameters, mix_parameters, in, out, size);
}

void Processor::BEADS_DECAY_RENDER(ProcessManualDelay)(
    bool delay_requested,
    SeedButtonState seed_button_state,
    const stmlib::GateFlags* seed_input,
    const bool* freeze,
    const ModulatedParameter& density,
    const Parameters& parameters,
    const MixParameters& mix_parameters,
    const FloatFrame* in,
    FloatFrame* out,
    size_t size) {
  BEADS_DECAY_RENDER(ProcessBlock)<true>(delay_requested, seed_button_state,
      seed_input, freeze, density, parameters, mix_parameters, in, out, size);
}

template<bool manual_delay>
void Processor::BEADS_DECAY_RENDER(ProcessBlock)(
    bool delay_requested,
#endif  // BEADS_EXTENDED_REVERB
    SeedButtonState seed_button_state,
    const stmlib::GateFlags* seed_input,
    const bool* freeze,
    const ModulatedParameter& density,
    const Parameters& parameters,
    const MixParameters& mix_parameters,
    const FloatFrame* in,
    FloatFrame* out,
    size_t size) {
  // TIME scan and the mix options run in their own copy of the block.
#ifdef BEADS_EXTENDED_REVERB
  if (options_) {
    ProcessWithOptionsCharacter(manual_delay, delay_requested,
        seed_button_state, seed_input, freeze, density, parameters,
        mix_parameters, in, out, size);
    return;
  }
#else
  if (manual_delay && options_) {
    BEADS_DECAY_RENDER(ProcessManualDelayWithOptions)(delay_requested,
        seed_button_state, seed_input, freeze, density, parameters,
        mix_parameters, in, out, size);
    return;
  }
  if (options_) {
    BEADS_DECAY_RENDER(ProcessWithOptions)(
        seed_button_state, seed_input, freeze, density, parameters,
        mix_parameters, in, out, size);
    return;
  }
#endif  // BEADS_EXTENDED_REVERB
  const float delay_mode = delay_mode_transition_ > 0.0f;
  const float threshold = delay_mode ? 0.98f : 0.99f;
  const float direction = !spectral_ && delay_mode_ != DELAY_MODE_NEVER &&
      parameters.size.base > threshold ? 1.0f : -1.0f;
  const float transition_direction = manual_delay
      ? (!spectral_ && delay_requested ? 1.0f : -1.0f) : direction;
  const float sr = sample_rate();
  delay_mode_transition_ += transition_direction * float(size) / sr;
  
  CONSTRAIN(delay_mode_transition_,
            -kDelayModeTransitionTime,
            +kDelayModeTransitionTime);
  
  float expo_fm_amount = 20.0f * (fabsf(density.base - 0.5f) - 0.225f);
  CONSTRAIN(expo_fm_amount, 0.0f, 1.0f);

  TriggerGenerator::Output triggers_buffer[size];
  DelayController::Output taps_buffer[size];
  bool gate_out[size];

  TriggerGenerator::Output* triggers = &triggers_buffer[0];
  DelayController::Output* taps = &taps_buffer[0];
  
  // Extract grain triggers.
  if (delay_mode) {
    triggers = NULL;
    trigger_generator_.EndClockTracking();
    trigger_generator_.DropGate();
    const bool free_running = seed_button_state == SEED_BUTTON_STATE_IGNORE;
    delay_controller_.Render(
        free_running ? SEED_BUTTON_STATE_LOCKED : seed_button_state,
        free_running ? NULL : seed_input,
        freeze,
        density.base,
        (1.0f - expo_fm_amount) * density.cv,
        expo_fm_amount * density.cv,
        parameters.time,
        parameters.shape,
        taps,
        size);
    for (size_t i = 0; i < size; ++i) {
      gate_out[i] = taps[i].gate;
    }
  } else {
    taps = NULL;
    delay_controller_.EndClockTracking();
    trigger_generator_.Render(
        seed_button_state,
        seed_input,
        density.base,
        (1.0f - expo_fm_amount) * density.cv,
        expo_fm_amount * density.cv,
        triggers,
        size,
        attack_trigger_);
    for (size_t i = 0; i < size; ++i) {
      gate_out[i] = triggers[i].gate;
    }
  }
  
  FloatFrame dry_signal[size];
  
  // Granular processing.
  const float feedback = mix_parameters.feedback;
  if (spectral_) {
    QuantizeDrySignal(in, dry_signal, size);
    spectral_processor_.Process(
        seed_button_state, seed_input, freeze, density, parameters, feedback,
        dry_signal, out, size);
  } else {
    switch (media_) {
      case MEDIA_DIGITAL:
        processor_digital_.Process(
            triggers, taps, freeze, parameters, feedback, mono_, in, out, size);
        copy(&in[0], &in[size], &dry_signal[0]);
        break;
    
      case MEDIA_VINTAGE_DIGITAL:
        processor_vintage_digital_.Process(
            triggers, taps, freeze, parameters, feedback, mono_, in, out, size);
        for (size_t i = 0; i < size; ++i) {
          dry_signal[i].l = static_cast<int32_t>(in[i].l * 4096.0f) / 4096.0f;
          dry_signal[i].r = static_cast<int32_t>(in[i].r * 4096.0f) / 4096.0f;
        }
        break;
    
      case MEDIA_CLEAN_TAPE:
        processor_clean_tape_.Process(
            triggers, taps, freeze, parameters, feedback, mono_, in, out,
            size);
        copy(&in[0], &in[size], &dry_signal[0]);
        break;
    
      case MEDIA_DIRTY_TAPE:
        processor_dirty_tape_.Process(
            triggers, taps, freeze, parameters, feedback, mono_, in, out,
            size);
        for (size_t i = 0; i < size; ++i) {
          dry_signal[i].l = MuLaw2Lin(
              Lin2MuLaw(
                  stmlib::Clip16(static_cast<int32_t>(in[i].l * 32768.0f))));
          dry_signal[i].r = MuLaw2Lin(
              Lin2MuLaw(
                  stmlib::Clip16(static_cast<int32_t>(in[i].r * 32768.0f))));
        }
        break;
    }
  
    if (evolving_feedback_ || !feedback_diffuser_.idle()) {
      feedback_diffuser_.Process(
          out, feedback, evolving_feedback_ && freeze[size - 1], size);
    }
    if (diffusion_ > 0.0f && !delay_mode) {
      diffuser_.Process(out, size);
    }
  }

  // Fade-out / Fade-in the dry signal when switching between granular and
  // Delay mode.
  const float wet_fade = SmoothStep(
      std::min(1.0f, fabsf(delay_mode_transition_) / kDelayModeFadeTime));
  
  // Dry/wet balance.
  const float post_gain_dry = 0.75f;
  const float post_gain_wet = 1.5f;
  const float dry_wet = mix_parameters.dry_wet;
  const float dry = (1.0f - dry_wet) * (1.0f + dry_wet) * post_gain_dry;
  const float wet = dry_wet * (2.0f - dry_wet) * post_gain_wet * wet_fade;

  stmlib::ParameterInterpolator dry_modulation(&dry_, dry, size);
  stmlib::ParameterInterpolator wet_modulation(&wet_, wet, size);

  for (size_t i = 0; i < size; ++i) {
    out[i] = dry_modulation.Next() * dry_signal[i] + \
        wet_modulation.Next() * out[i];
  }
  
  // Wow and flutter simulation.
  if (media_ == MEDIA_DIRTY_TAPE) {
    wow_and_flutter_.Process(out, size);
  }
  
  pre_reverb_limiter_.Process(out, size);
  
  // Reverb.
  const bool caveman = media_ != MEDIA_DIGITAL;
  const float reverb = spectral_
      ? spectral_processor_.ReverbSend(mix_parameters.reverb_amount, feedback)
      : mix_parameters.reverb_amount;
  // Spectral goes through ProcessReverb, which ramps the decay over the block.
  if (spectral_) {
    BEADS_DECAY_RENDER(ProcessReverb)(reverb, out, size);
  } else {
    const float reverb_mix = reverb * reverb * 0.9f;
#ifndef BEADS_FIXED_REVERB_DECAY
    const float reverb_time = reverb * reverb * reverb;
#endif  // BEADS_FIXED_REVERB_DECAY
    reverb_.set_mix(reverb_mix, reverb * reverb);
#ifdef BEADS_FIXED_REVERB_DECAY
    reverb_.set_time(Reverb::fixed_decay());
#elif defined(BEADS_EXTENDED_REVERB)
    reverb_.set_time(Reverb::fixed_decay() ? Reverb::fixed_decay()
        : caveman
            ? (0.45f + 0.5f * reverb_time)
            : (0.3f + 0.6f * reverb_time));
#else
    reverb_.set_time(caveman
        ? (0.45f + 0.5f * reverb_time)
        : (0.3f + 0.6f * reverb_time));
#endif  // BEADS_FIXED_REVERB_DECAY
    reverb_.set_lp(
        caveman ? 0.4f : (media_ == MEDIA_VINTAGE_DIGITAL ? 0.75f : 0.6f));
#ifdef BEADS_EXTENDED_REVERB
    reverb_.RenderCharacter(reverb_character_, out, size);
#else
    if (clouds_style_) {
      reverb_.ProcessClouds(out, size);
    } else {
      reverb_.Process(out, size);
    }
#endif  // BEADS_EXTENDED_REVERB
  }
  
  // Final clipping/limiting
  output_limiter_.ProcessOutput(
      out, size, output_limiter_mode_, sr);
  
  if (mix_parameters.output_gate) {
    for (size_t i = 0; i < size; ++i) {
      out[i].l = (out[i].l + out[i].r) * 0.5f;
      out[i].r = trigger_generator_.StretchGate(
          triggers && triggers[i].added, gate_out[i]) ? -0.8f : 0.0f;
    }
  } else {
    trigger_generator_.DropGate();
  }
}

#if !defined(BEADS_FIXED_REVERB_DECAY) && !defined(BEADS_EXTENDED_REVERB)
void Processor::QuantizeDrySignal(
    const FloatFrame* in,
    FloatFrame* out,
    size_t size) {
  // As the granular path's dry signal.
  switch (media_) {
    case MEDIA_VINTAGE_DIGITAL:
      for (size_t i = 0; i < size; ++i) {
        out[i].l = static_cast<int32_t>(in[i].l * 4096.0f) / 4096.0f;
        out[i].r = static_cast<int32_t>(in[i].r * 4096.0f) / 4096.0f;
      }
      break;

    case MEDIA_DIRTY_TAPE:
      for (size_t i = 0; i < size; ++i) {
        out[i].l = MuLaw2Lin(
            Lin2MuLaw(
                stmlib::Clip16(static_cast<int32_t>(in[i].l * 32768.0f))));
        out[i].r = MuLaw2Lin(
            Lin2MuLaw(
                stmlib::Clip16(static_cast<int32_t>(in[i].r * 32768.0f))));
      }
      break;

    default:
      copy(&in[0], &in[size], &out[0]);
      break;
  }
}
#endif  // BEADS_FIXED_REVERB_DECAY || BEADS_EXTENDED_REVERB

}  // namespace beads
