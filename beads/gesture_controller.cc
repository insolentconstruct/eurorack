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
// Profile gestures and their feedback.

#include "beads/gesture_controller.h"

#include "stmlib/system/system_clock.h"

#include "beads/blob/synth_choice.h"
#include "beads/gain_control.h"
#include "beads/settings.h"
#include "beads/ui.h"

namespace beads {

using namespace stmlib;

void GestureController::Init(Ui* ui, Settings* settings) {
  ui_ = ui;
  settings_ = settings;
  cue_time_ = 0;
  cue_active_ = false;
  ui_->return_processor_ = PROCESSOR_GRANULAR;
  ui_->active_processor_ = settings_->processor_mode();
  ui_->abyss_cv_destination_ = 0;
  ui_->processor_busy_ = false;
  ui_->processor_cue_pending_ = false;
  cue_ = plaits_bank_cues_[0];
  manual_delay_requested_ = false;
  trim_flag_ = false;
  self_play_requested_ = false;
  state_saved_ = false;
}

void GestureController::LoadOptions() {
  const uint8_t amount_slots[MIX_PARAMETER_LAST] = {
    AMOUNT_FEEDBACK, AMOUNT_DRY_WET, AMOUNT_REVERB
  };
  for (int i = 0; i < MIX_PARAMETER_LAST; ++i) {
    amount_feature_[i] = settings_->profile().Amount(amount_slots[i]);
  }
}

void GestureController::OnChord(uint8_t slot) {
  bool pot_touched = false;
  // The edit ends before an action's save, with no SysTick edit in between.
  const uint32_t primask = __get_PRIMASK();
  __disable_irq();
  for (int i = 0; i < MIX_PARAMETER_LAST; ++i) {
    pot_touched = pot_touched ||
        ui_->assignable_cv_pot_[i].editing_hidden_parameter();
    ui_->assignable_cv_pot_[i].Unlock();
  }
  __set_PRIMASK(primask);
  state_saved_ = false;
  DoAction(slot);
  // The [A] release's own event is consumed here. After the action's State
  // save, only an options amount can still be unsaved.
  if (pot_touched && state_saved_) {
    settings_->SaveOptions();
  } else if (pot_touched) {
    settings_->SaveState();
  }
  // A held [A] goes on editing its knobs. One open sample is not a release.
  // A press made since the chord keeps its own release.
  // As on any [A] press, a knob moves 3% before it edits, so that noise does
  // not change an amount.
  __disable_irq();
  if (ui_->ignore_release_[SWITCH_MEDIA] &&
      !ui_->switches_.released(SWITCH_MEDIA) &&
      !ui_->switches_.up(SWITCH_MEDIA)) {
    for (int i = 0; i < MIX_PARAMETER_LAST; ++i) {
      if (ui_->media_amount(i)) {
        ui_->assignable_cv_pot_[i].Lock();
      }
    }
    ui_->media_relocked_ = true;
  }
  __set_PRIMASK(primask);
}

bool GestureController::OnReleased(const Event& e) {
  if (uint32_t(e.data) >= kSelfPlayHoldTime) {
    // While the voice plays with no input, a hold only starts or stops it.
    if (!DoAction(ACTION_HOLD) &&
        !(ui_->grain_voice_ && ui_->no_input_)) {
      State* state = settings_->mutable_state();
      if (state->gain != 0) {
        state->gain = 0;
        settings_->SaveState();
      }
      ui_->gain_control_->Restart();
    }
    return true;
  }
  return false;
}

void GestureController::ProcessAmount(
    int i, PotController* p, uint32_t* press_time) {
  State* state = settings_->mutable_state();
  // Big hack to prevent the long press detection to fire!
  *press_time = system_clock.milliseconds();
  const ProfileFeature feature = amount_feature_[i];
  if (feature == FEATURE_GAIN_KNOB) {
    state->gain = 1.0f + p->hidden_parameter() * 255.0f;
  } else if (feature == FEATURE_WIDTH) {
    settings_->set_stereo_width(StereoWidthFromPot(
        p->hidden_parameter(), settings_->stereo_width()));
  } else if (feature == FEATURE_DIFFUSION) {
    settings_->set_diffusion(p->hidden_parameter());
  }
}

bool GestureController::StepAssignment() {
  State* state = settings_->mutable_state();
  if (ui_->active_processor_ == PROCESSOR_ABYSS) {
    if (settings_->width_assigned() || settings_->diffusion_assigned()) {
      // Keep the Granular target and cycle a temporary Abyss destination.
      ui_->abyss_cv_destination_ = (ui_->abyss_cv_destination_ + 1) % 3;
      return false;
    }
    const uint8_t destination = state->assignable_cv_destination;
    if (destination == 3) {
      // Step away from Gravity if it dominates the current assignment.
      const uint8_t* amounts = state->assignable_cv_amount;
      state->assignable_cv_destination =
          amounts[0] >= amounts[1] && amounts[0] >= amounts[2] ? 1 : 0;
    } else {
      state->assignable_cv_destination = (destination + 1) % 3;
    }
    return true;
  }
  // In Oliverb and Spectral, offer the width assignment only in synth mode.
  const bool width_heard = ui_->synth_mode_ ||
      (ui_->active_processor_ != PROCESSOR_OLIVERB &&
       ui_->active_processor_ != PROCESSOR_SPECTRAL);
  // Diffusion plays in the grains and Oliverb only (#478).
  const bool diffusion_heard = !ui_->synth_mode_ &&
      ui_->active_processor_ != PROCESSOR_SPECTRAL;
  // Resonator damping comes last, then FEEDBACK again.
  if (ui_->resonator_assigned_) {
    ui_->resonator_assigned_ = false;
  } else if (settings_->width_assigned()) {
    // One store moves the target from width to diffusion.
    settings_->set_diffusion_assigned(diffusion_heard);
    if (!settings_->diffusion_assigned()) {
      settings_->set_width_assigned(false);
      ui_->resonator_assigned_ = ui_->resonator_available();
    }
  } else if (settings_->diffusion_assigned()) {
    settings_->set_diffusion_assigned(false);
    ui_->resonator_assigned_ = ui_->resonator_available();
  } else if (state->assignable_cv_destination == 2 && ui_->stereo_width_ &&
             width_heard && settings_->profile().adjustable(FEATURE_WIDTH)) {
    settings_->set_width_assigned(true);
  } else if (state->assignable_cv_destination == 2 && diffusion_heard &&
             settings_->diffusion_assignable() &&
             settings_->profile().adjustable(FEATURE_DIFFUSION)) {
    settings_->set_diffusion_assigned(true);
  } else if (state->assignable_cv_destination == 2 && ui_->resonator_available()) {
    state->assignable_cv_destination = 0;
    ui_->resonator_assigned_ = true;
  } else {
    state->assignable_cv_destination =
        state->assignable_cv_destination == 3 ? 0
            : (state->assignable_cv_destination + 1) % 3;
  }
  return true;
}

// Its record holds any refused option: no stale cue while it saves. A
// refusal shows when DoEvents ends.
void GestureController::SaveOptions() {
  ui_->options_save_refused_ = false;
  settings_->SaveOptions();
}

/* static */
const GestureController::BankCue
GestureController::plaits_bank_cues_[kNumPlaitsBanks] = {
  { { 0, 255, 0 }, PULSE_STEADY },
  { { 255, 0, 0 }, PULSE_STEADY },
  { { 255, 255, 0 }, PULSE_STEADY },
};

void GestureController::StepPlaitsBank() {
  const uint8_t bank = uint8_t(
      (settings_->FeatureValue(FEATURE_PLAITS_BANK) + 1) %
          settings_->profile().Values(FEATURE_PLAITS_BANK));
  settings_->SetFeatureValue(FEATURE_PLAITS_BANK, bank);
  SaveOptions();
  // Past three banks the colours repeat until Hygrostat's bank colours.
  const BankCue& cue = plaits_bank_cues_[bank % kNumPlaitsBanks];
  ShowCue(cue.color, cue.pulses);
}

void GestureController::StepRingsPolyphony() {
  const uint8_t polyphony = uint8_t(
      (settings_->FeatureValue(FEATURE_RINGS_POLYPHONY) + 1) %
          kFeatureDefinitions[FEATURE_RINGS_POLYPHONY].values);
  settings_->SetFeatureValue(FEATURE_RINGS_POLYPHONY, polyphony);
  SaveOptions();
  // Rings' colours: green, yellow, red for one, two, four voices.
  ShowCue(kOptionColors[polyphony], PULSE_STEADY);
}

void GestureController::ObserveProcessor(ProcessorMode active, bool busy) {
  if (active == PROCESSOR_ABYSS && ui_->active_processor_ != active) {
    ui_->abyss_cv_destination_ = 0;
  }
  ui_->active_processor_ = active;
  ui_->processor_busy_ = busy;
  if (ui_->processor_cue_pending_ && !busy &&
      active == settings_->processor_mode()) {
    const uint32_t now = system_clock.milliseconds();
    // Let both warning flashes finish before showing the destination.
    if (cue_active_ && cue_.pulses == PULSE_DOUBLE &&
        uint32_t(now - cue_time_) < kOptionsSecondFlashEnd) {
      return;
    }
    const OptionValue cue = FindOptionValue(FEATURE_PROCESSOR, active);
    ShowCue(cue.color, cue.pulses);
    ui_->processor_cue_pending_ = false;
  }
}

void GestureController::WarnProcessor() {
  if (ui_->mode_ == Ui::MODE_PANIC) {
    return;  // Refused without covering the rejection blink.
  }
  const Leds::Color red = { 255, 0, 0 };
  ShowCue(red, PULSE_DOUBLE);
}

// SysTick draws the cue: it must never see a new colour with an old time.
void GestureController::ShowCue(Leds::Color color, PulsePattern pulses) {
  const uint32_t primask = __get_PRIMASK();
  __disable_irq();
  cue_.color = color;
  cue_.pulses = pulses;
  cue_time_ = system_clock.milliseconds();
  cue_active_ = true;
  __set_PRIMASK(primask);
}

void GestureController::ToggleSpectral() {
  if (ui_->mode_ != Ui::MODE_NORMAL ||
      ui_->options_.stage() != Options::STAGE_INACTIVE ||
      ui_->options_.commit_requested() || ui_->freeze_button_state_ ||
      ui_->freeze_led_state_ || ui_->processor_busy_ ||
      ui_->active_processor_ != settings_->processor_mode()) {
    WarnProcessor();
    return;
  }

  const ProcessorMode next = ui_->active_processor_ == PROCESSOR_SPECTRAL
      ? ui_->return_processor_ : PROCESSOR_SPECTRAL;
  ui_->return_processor_ = next == PROCESSOR_SPECTRAL
      ? ui_->active_processor_ : PROCESSOR_GRANULAR;
  settings_->SetFeatureValue(FEATURE_PROCESSOR, next);
  SaveOptions();
  ui_->processor_cue_pending_ = true;
  cue_active_ = false;
}

bool GestureController::DoAction(uint8_t slot) {
  const bool fallback = settings_->synth() == SYNTH_BEADS &&
      ui_->playing_synth_ == SYNTH_PLAITS &&
      !(ui_->playable_synths_ & (1 << SYNTH_BEADS));
  const ProfileFeature feature = fallback && slot == ACTION_HOLD
      ? FEATURE_SYNTH_START : settings_->profile().Action(slot);
  // A missing wavetable leaves the fallback bank and start gesture available.
  if (slot == ACTION_FREEZE && ui_->synth_mode_ &&
      (fallback || feature != FEATURE_SYNTH_START)) {
    if (ui_->playing_synth_ == SYNTH_RINGS) {
      StepRingsPolyphony();
      return true;
    } else if (ui_->playing_synth_ == SYNTH_PLAITS) {
      StepPlaitsBank();
      return true;
    }
  }
  if (feature == FEATURE_MONOPHONIC) {
    // Only the grains and the wavetable synth play it (#478).
    if (ui_->synth_mode_ ? ui_->playing_synth_ != SYNTH_BEADS
        : ui_->active_processor_ != PROCESSOR_GRANULAR) {
      WarnProcessor();
      return true;
    }
    State* state = settings_->mutable_state();
    if (settings_->profile().adjustable(feature)) {
      state->monophonic_mode = !state->monophonic_mode;
      state_saved_ = settings_->SaveState();
    }
    return true;
  } else if (feature == FEATURE_MANUAL_DELAY) {
    if (!ui_->synth_mode_ && ui_->processor_mode() == PROCESSOR_GRANULAR) {
      manual_delay_requested_ = !manual_delay_requested_;
      ShowCue(kOptionColors[manual_delay_requested_ ? 1 : 0], PULSE_STEADY);
    }
    return true;
  } else if (feature == FEATURE_TRIM) {
    if (ui_->active_processor_ != PROCESSOR_GRANULAR) {
      WarnProcessor();
      return true;
    }
    trim_flag_ = true;
    ui_->freeze_button_state_ = false;
    return true;
  } else if (feature == FEATURE_SYNTH_START &&
      settings_->self_play_on_request() && ui_->no_input_) {
    // A refused start leaves the gain alone.
    if (ui_->processor_mode() == PROCESSOR_GRANULAR &&
        !ui_->should_ignore_state_change()) {
      self_play_requested_ = true;
    } else {
      WarnProcessor();
    }
    return true;
  } else if (feature == FEATURE_PROCESSOR) {
    ToggleSpectral();
    return true;
  } else if (kFeatureDefinitions[feature].field != kNoField &&
      !kFeatureDefinitions[feature].stateless) {
    // Saved as from its options page, with that page's colour.
    // A later gesture acts on the pending page value and replaces its edit.
    const uint8_t current = ui_->options_.edited(feature)
        ? ui_->options_.Value(feature) : settings_->FeatureValue(feature);
    const uint8_t value = feature == FEATURE_SYNTH
        ? NextSynth(current, ui_->playable_synths_) : !current;
    settings_->SetFeatureValue(feature, value);
    ui_->options_.PublishGesture(feature, value);
    SaveOptions();
    const OptionValue cue = FindOptionValue(feature, value);
    ShowCue(cue.color, cue.pulses);
    return true;
  }
  return false;
}

}  // namespace beads
