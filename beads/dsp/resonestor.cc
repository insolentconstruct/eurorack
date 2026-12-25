// Copyright 2014 Emilie Gillet.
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
// Resonestor, from Matthias Puech's Parasites firmware for Clouds.

#include "beads/dsp/resonestor.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "stmlib/dsp/dsp.h"
#include "stmlib/dsp/parameter_interpolator.h"
#include "stmlib/dsp/units.h"
#include "stmlib/utils/random.h"

namespace beads {

using namespace stmlib;

static const float chords[3][18] = {
  { 0.0f, 4.0f/128.0f, 16.0f/128.0f, 4.0f/128.0f, 4.0f/128.0f,
    12.0f, 12.0f, 4.0f, 4.0f,
    3.0f, 3.0f, 2.0f, 4.0f,
    3.0f, 4.0f, 3.0f, 4.0f,
    4.0f },
  { 0.0f, 8.0f/128.0f, 32.0f/128.0f, 7.0f, 12.0f,
    24.0f, 7.0f, 7.0f, 7.0f,
    7.0f, 7.0f, 7.0f, 7.0f,
    7.0f, 7.0f, 7.0f, 7.0f,
    7.0f },
  { 0.0f, 12.0f/128.0f, 48.0f/128.0f, 7.0f + 4.0f/128.0f, 12.0f + 4.0f/128.0f,
    36.0f, 19.0f, 12.0f, 11.0f,
    10.0f, 12.0f, 12.0f, 12.0f,
    14.0f, 14.0f, 16.0f, 16.0f,
    16.0f }
};

const float kPlateau = 2.0f;
const float kBasePitch = 261.626f;
const float kMinBurst = 0.15f;
const float kMaxBurst = 0.85f;
// A Hermite tap reads one sample before it and two after: these keep it
// in its own line.
const float kMinTap = 2.0f;
const float kMaxTap = float(kResonestorMaxComb - 3);
// The loop is linear; the excitation is ducked so that a driven voice stays
// under the clamp on the samples written to its combs, as in Elements' tube.
// A pluck alone peaks under kDuckStart. The dead band keeps the gain still
// between the peaks of a steady tone: a sawtooth on it would be amplified by
// a lightly damped comb.
const float kDuckStart = 2.0f;
const float kDuckEnd = 4.0f;
const float kCombLimit = 8.0f;
const float kDuckBand = 0.1f;
const float kDuckRelease = 0.5f;  // Seconds.
const float kDuckRecovery = 1.0f;  // Seconds.

inline float InterpolatePlateau(const float* table, float index, float size) {
  index *= size;
  MAKE_INTEGRAL_FRACTIONAL(index)
  float a = table[index_integral];
  float b = table[index_integral + 1];
  if (index_fractional < 1.0f / kPlateau) {
    return a + (b - a) * index_fractional * kPlateau;
  } else {
    return b;
  }
}

// Mantissa by a quadratic, within 0.005: enough for a comb's decay.
inline float Log2(float x) {
  int32_t bits;
  memcpy(&bits, &x, sizeof(bits));
  const float exponent = float(((bits >> 23) & 255) - 128);
  bits = (bits & 0x807fffff) | 0x3f800000;
  float m;
  memcpy(&m, &bits, sizeof(m));
  return exponent + (-0.34484843f * m + 2.02466578f) * m - 0.67487759f;
}

void Resonestor::Init(float* buffer, float sample_rate) {
  engine_.Init(buffer);
  // Unused, but Start() reads them.
  engine_.SetLFOFrequency(LFO_1, 0.0f);
  engine_.SetLFOFrequency(LFO_2, 0.0f);
  sample_rate_ = sample_rate;
  spread_amount_ = 0.0f;
  stereo_ = 0.0f;
  burst_time_ = 0.0f;
  burst_comb_ = 1.0f - kMinBurst;
  burst_duration_ = 0.0f;
  mix_ = 0.0f;
  trigger_ = button_ = freeze_ = pluck_ = false;
  std::fill(&last_[0][0], &last_[0][0] + 4, 0.0f);
  click_[0] = click_[1] = 0.0f;
#ifdef TEST
  configurations_ = 0;
  duck_off_ = false;
  forced_feedback_[0] = forced_feedback_[1] = -1.0f;
  clamped_ = 0;
  trace_ = NULL;
#endif  // TEST
  for (int i = 0; i < 3; i++) {
    spread_delay_[i] = Random::GetFloat() * 3999;
  }
  burst_lp_.Init();
  for (int v = 0; v < 2; v++) {
    pitch_[v] = 0.0f;
    chord_[v] = 0.0f;
    feedback_[v] = 0.0f;
    narrow_[v] = 0.001f;
    damp_[v] = 1.0f;
    harmonicity_[v] = 1.0f;
    std::fill(&offset_[v][0], &offset_[v][RANDOM_LAST], 0.0f);
    for (int p = 0; p < 4; p++) {
      lp_[p][v].Init();
      bp_[p][v].Init();
    }
    Restart(v);
  }
  // Both voices, so that every tap is legal from the first sample.
  for (voice_ = 1; voice_ >= 0; --voice_) {
    Configure();
    Snap(voice_);
  }
  input_[0] = input_[1] = 1.0f;
  route_[1] = 0.0f;  // Voice 0 plays: only it is fed.
  voice_ = 0;
  configured_ = 0;
#ifdef TEST
  configurations_ = 0;
#endif  // TEST
}

// What a pluck clears, so that nothing from before it is heard again.
void Resonestor::Restart(int v) {
  for (int p = 0; p < 4; p++) {
    lp_[p][v].Reset();
    bp_[p][v].Reset();
  }
  peak_[v] = 0.0f;
  duck_[v] = 1.0f;
  fade_[v] = 1.0f;
  age_[v] = 0;
  // A voice cut off before its fade ended would step the output: what it was
  // playing fades out instead.
  for (int i = 0; i < 2; i++) {
    click_[i] += last_[v][i];
    last_[v][i] = 0.0f;
  }
}

void Resonestor::OutputGains(int v, float* gains) const {
  const float n = 1.0f + 0.5f * narrow_[v];
  gains[0] = n * (0.25f * (1.0f - stereo_));  // Narrow.
  gains[1] = n * (0.25f + 0.25f * stereo_);  // Wide.
}

// Taps, feedbacks and gains go to their targets at once.
void Resonestor::Snap(int v) {
  for (int p = 0; p < 4; p++) {
    delay_[p][v] = comb_delay_[p][v];
    harmonic_[p][v] = harmonic_delay_[p][v];
    loop_[p][v] = comb_feedback_[p][v];
    lp_[p][v].set_g_r(lp_target_[p][v].g, lp_target_[p][v].r);
    bp_[p][v].set_g_r(bp_target_[p][v].g, bp_target_[p][v].r);
  }
  OutputGains(v, gain_[v]);
  route_[v] = float(v == voice_);
}

// What this pluck's draw adds to the knob and CV: nothing, and no random number
// taken, without randomness.
inline float Draw(const RandomizedParameter& p, float range, bool clamp) {
  if (p.randomness_amount() <= 0.0f) {
    return 0.0f;
  }
  return p.value(NULL, 0, range, clamp) - Resonestor::Steady(p);
}

// Parasites' mapping (granular_processor.cc), on Beads' controls.
void Resonestor::SetControls(
    const Controls& controls, bool trigger, bool freeze) {
  // The voice changes first, so a trigger's controls go to the voice it
  // starts and leave the ringing one alone. The button and the jack each
  // pluck, so that a held one masks neither's edges.
  pluck_ = (controls.button && !button_) || (trigger && !trigger_);
  button_ = controls.button;
  trigger_ = trigger;
  const bool froze = freeze && !freeze_;
  freeze_ = freeze;
  if (pluck_ && !freeze_) {
    voice_ = !voice_;
  }
  if (froze) {
    voice_ = !voice_;
  }
  if (pluck_) {
    offset_[voice_][RANDOM_PITCH] =
        Draw(controls.random[RANDOM_PITCH], 24.0f, false);
    for (int i = RANDOM_CHORD; i < RANDOM_LAST; ++i) {
      offset_[voice_][i] = Draw(controls.random[i], 1.0f, true);
    }
  }
  float chord = controls.chord + offset_[voice_][RANDOM_CHORD];
  CONSTRAIN(chord, 0.0f, 1.0f);

  if (!controls.hold_tuning || pluck_ || froze) {
    float pitch = controls.pitch + offset_[voice_][RANDOM_PITCH];
    CONSTRAIN(pitch, -96.0f, 96.0f);
    // A voice configured with the held tuning is configured again.
    if (pitch != pitch_[voice_] || chord != chord_[voice_]) {
      configured_ &= ~(1 << voice_);
    }
    pitch_[voice_] = pitch;
    chord_[voice_] = chord;
  }

  // Parasites' position: darker and longer to brighter and shorter. Its ends
  // are silent (low-pass shut, no length), so TIME stops short of them.
  // The burst's colour and the scatter are set at the pluck: live, they are
  // jumps of whole samples.
  if (pluck_) {
    float burst = controls.burst + offset_[voice_][RANDOM_BURST];
    CONSTRAIN(burst, 0.0f, 1.0f);
    burst = kMinBurst + burst * (kMaxBurst - kMinBurst);
    burst_lp_.set_f_q<FREQUENCY_FAST>(burst * burst * 0.5f, 0.8f);
    burst_comb_ = 1.0f - burst;
    burst_duration_ = 1.0f - burst;
    spread_amount_ = controls.spread;
  }
  stereo_ = controls.spread;
  harmonicity_[voice_] = 1.0f - controls.harmonics * 0.5f;

  // Low-pass counter-clockwise of noon, band-pass clockwise.
  const float narrow = narrow_[voice_];
  const float damp = damp_[voice_];
  float t = controls.damping + offset_[voice_][RANDOM_DAMPING];
  CONSTRAIN(t, 0.0f, 1.0f);
  if (t < 0.5f) {
    narrow_[voice_] = 0.001f;
    float l = 1.0f - (0.5f - t) / 0.5f;
    l = l * (1.0f - 0.08f) + 0.08f;
    damp_[voice_] = l * l;
  } else {
    damp_[voice_] = 1.0f;
    float n = (t - 0.5f) / 0.5f * 1.35f;
    n *= n * n * n;
    narrow_[voice_] = 0.001f + n * n * 0.6f;
  }
  // A pluck's own draw must reach its filters at once, too.
  if (narrow != narrow_[voice_] || damp != damp_[voice_]) {
    configured_ &= ~(1 << voice_);
  }

  // Seconds-long decays fill the middle; infinite near the top.
  float d = (controls.decay - 0.05f) / 0.9f;
  if (d < 0.0f) {
    d = 0.0f;
  }
  d *= d * d;
  d *= d * d;
  d *= d * d;
  feedback_[voice_] = d * 20.0f;
}

void Resonestor::Process(const Controls& controls, const bool* trigger,
    const bool* notice, const bool* freeze, const FloatFrame* in,
    FloatFrame* out, size_t size) {
  std::copy(&in[0], &in[size], &out[0]);
  configured_ = 0;
  // Render up to each SEED or FREEZE edge, so that none is lost.
  size_t start = 0;
  for (size_t i = 1; i <= size; ++i) {
    if (i == size || trigger[i] != trigger[start] ||
        freeze[i] != freeze[start]) {
      SetControls(controls, trigger[start], freeze[start]);
      Render(&out[start], &notice[start], i - start, size - start);
      start = i;
    }
  }
  // The ramps end on their targets, without the sum of their steps' rounding.
  for (int v = 0; v < 2; v++) {
    for (int p = 0; p < 4; p++) {
      delay_[p][v] = comb_delay_[p][v];
      harmonic_[p][v] = harmonic_delay_[p][v];
    }
  }
  // Parasites has no DRY/WET here; ramp it as MI ramps it elsewhere.
  ParameterInterpolator mix(&mix_, controls.mix, size);
  for (size_t i = 0; i < size; ++i) {
    const float m = mix.Next();
    out[i].l = in[i].l + (out[i].l - in[i].l) * m;
    out[i].r = in[i].r + (out[i].r - in[i].r) * m;
  }
}

void Resonestor::Configure() {
#ifdef TEST
  ++configurations_;
#endif  // TEST
  // Comb filter pitches.
  comb_period_[0][voice_] = sample_rate_ / kBasePitch / \
      SemitonesToRatio(pitch_[voice_]);
  CONSTRAIN(comb_period_[0][voice_], kMinTap, kMaxTap);
  for (int p = 1; p < 4; p++) {
    float pitch = InterpolatePlateau(chords[p - 1], chord_[voice_], 16);
    comb_period_[p][voice_] = comb_period_[0][voice_] / \
        SemitonesToRatio(pitch);
    CONSTRAIN(comb_period_[p][voice_], kMinTap, kMaxTap);
  }

  // LP/BP filter frequencies and feedback; libm's powf would need errno.
  const float log2_feedback = Log2(feedback_[voice_]);
  for (int p = 0; p < 4; p++) {
    float freq = 1.0f / comb_period_[p][voice_];
    Svf filter;
    filter.set_f_q<FREQUENCY_FAST>(freq, narrow_[voice_]);
    bp_target_[p][voice_].g = filter.g();
    bp_target_[p][voice_].r = filter.r();
    float lp_freq = (2.0f * freq + 1.0f) * damp_[voice_];
    CONSTRAIN(lp_freq, 0.0f, 1.0f);
    filter.set_f_q<FREQUENCY_FAST>(lp_freq, 0.4f);
    lp_target_[p][voice_].g = filter.g();
    lp_target_[p][voice_].r = filter.r();
    // Shorten the line by the low-pass's delay well under its cutoff, r / 2g
    // samples, so a damped comb stays in tune.
    float lag = 0.5f * filter.r() / filter.g();
    CONSTRAIN(lag, 0.0f, 0.25f * comb_period_[p][voice_]);
    comb_delay_[p][voice_] = std::max(comb_period_[p][voice_] - lag, kMinTap);
    harmonic_delay_[p][voice_] =
        std::max(comb_delay_[p][voice_] * harmonicity_[voice_], kMinTap);
    // Passive: never over 1, whatever the decay asks for.
    comb_feedback_[p][voice_] = feedback_[voice_] > 0.0f
        ? std::min(Exp2Safe(
              log2_feedback * comb_period_[p][voice_] / sample_rate_), 1.0f)
        : 0.0f;
#ifdef TEST
    if (forced_feedback_[voice_] >= 0.0f) {
      comb_feedback_[p][voice_] = forced_feedback_[voice_];
    }
#endif  // TEST
  }
}

// The block ends `remaining` samples from here, where every ramp ends.
void Resonestor::Render(FloatFrame* in_out, const bool* notice, size_t size,
    size_t remaining) {
  typedef E::Reserve<kResonestorMaxComb,
    E::Reserve<kResonestorMaxComb,
    E::Reserve<kResonestorMaxComb,
    E::Reserve<kResonestorMaxComb,
    E::Reserve<300,  /* bc */
    E::Reserve<6000,  /* bd */
    E::Reserve<kResonestorMaxComb,
    E::Reserve<kResonestorMaxComb,
    E::Reserve<kResonestorMaxComb,
    E::Reserve<kResonestorMaxComb> > > > > > > > > > Memory;
  E::DelayLine<Memory, 0> c00;
  E::DelayLine<Memory, 1> c10;
  E::DelayLine<Memory, 2> c20;
  E::DelayLine<Memory, 3> c30;
  E::DelayLine<Memory, 4> bc;
  E::DelayLine<Memory, 5> bd;
  E::DelayLine<Memory, 6> c01;
  E::DelayLine<Memory, 7> c11;
  E::DelayLine<Memory, 8> c21;
  E::DelayLine<Memory, 9> c31;
  E::Context c;

  // Edges split a block into segments, but the controls do not change within
  // it: once per voice bounds the work, however many edges there are.
  if (!(configured_ & (1 << voice_))) {
    configured_ |= 1 << voice_;
    Configure();
  }

  // A trigger starts a burst, on a voice that keeps nothing of its last note.
  if (pluck_) {
    Restart(voice_);
    Snap(voice_);
    // The burst goes to this voice alone, at once.
    route_[!voice_] = 0.0f;
    input_[voice_] = 1.0f;
    burst_time_ = comb_period_[0][voice_];
    burst_time_ *= 2.0f * burst_duration_;

    for (int i = 0; i < 3; i++) {
      spread_delay_[i] = Random::GetFloat() * (bd.length - 1);
    }
  }

  // Control-rate terms, once per block.
  const float comb_fb = 0.6f - burst_comb_ * 0.4f;
  float comb_del = burst_comb_ * bc.length;
  if (comb_del <= 1.0f) {
    comb_del = 1.0f;
  }
  const float release = 1.0f / (kDuckRelease * sample_rate_);
  const float recovery = 1.0f / (kDuckRecovery * sample_rate_);
  // 2.5 ms of notice, the last sample of which the pluck takes.
  const float fade = 1.0f / (sample_rate_ * 0.0025f - 1.0f);
  const int landing = freeze_ ? voice_ : !voice_;
  // FREEZE keeps the voice, so a pluck takes no input from it.
  const int closing = freeze_ ? -1 : voice_;
  const float declick = 1.0f - 1.0f / (sample_rate_ * 0.0025f);

  ParameterInterpolator delay[4][2];
  ParameterInterpolator harmonic[4][2];
  ParameterInterpolator loop[4][2];
  ParameterInterpolator gain[2][2];
  ParameterInterpolator route[2];
  for (int v = 0; v < 2; v++) {
    for (int p = 0; p < 4; p++) {
      delay[p][v].Init(&delay_[p][v], comb_delay_[p][v], remaining);
      harmonic[p][v].Init(&harmonic_[p][v], harmonic_delay_[p][v], remaining);
      loop[p][v].Init(&loop_[p][v], comb_feedback_[p][v], remaining);
    }
    float target[2];
    OutputGains(v, target);
    gain[v][0].Init(&gain_[v][0], target[0], remaining);
    gain[v][1].Init(&gain_[v][1], target[1], remaining);
    route[v].Init(&route_[v], float(v == voice_), remaining);
  }

  // The filters' coefficients ramp too; the filters hold where they stand.
  const float step = 1.0f / float(remaining);
  Coefficients lp_step[4][2];
  Coefficients bp_step[4][2];
  for (int v = 0; v < 2; v++) {
    for (int p = 0; p < 4; p++) {
      lp_step[p][v].g = (lp_target_[p][v].g - lp_[p][v].g()) * step;
      lp_step[p][v].r = (lp_target_[p][v].r - lp_[p][v].r()) * step;
      bp_step[p][v].g = (bp_target_[p][v].g - bp_[p][v].g()) * step;
      bp_step[p][v].r = (bp_target_[p][v].r - bp_[p][v].r()) * step;
    }
  }

  while (size--) {
    engine_.Start(&c);

    // Tested before counting down: the shortest burst is still one sample.
    float burst_gain = burst_time_ > 0.0f ? 1.0f : 0.0f;
    burst_time_--;

    float random = Random::GetFloat() * 2.0f - 1.0f;
    // Burst noise through a comb and a low-pass.
    c.Read(random, burst_gain);
    c.InterpolateHermite(bc, comb_del, comb_fb);
    c.Write(bc, 1.0f);
    float burst;
    c.Write(burst);
    c.Load(burst_lp_.Process<FILTER_MODE_LOW_PASS>(burst));
    c.Write(burst);

    // Mono, so that either input excites the sounding voice.
    c.Load(burst);
    c.Read(in_out->l, 0.5f);
    c.Read(in_out->r, 0.5f);
    c.Write(bd, 0.0f);

    // While a pluck is on its way, the voice it will land on fades out.
    const bool coming = *notice++;
    float excitation[2];
    float tap[4][2];
    float harmonic_tap[4][2];
    float amount[4][2];
    for (int v = 0; v < 2; v++) {
      fade_[v] += coming && v == landing ? -fade : fade;
      CONSTRAIN(fade_[v], 0.0f, 1.0f);
      // A pluck takes the input from the sounding voice, which closes over
      // the notice rather than in one step, and reopens as gently if FREEZE
      // moves the voices first.
      // Each way has one end to stop at.
      input_[v] = coming && v == closing
          ? std::max(input_[v] - fade, 0.0f)
          : std::min(input_[v] + fade, 1.0f);
      excitation[v] = route[v].Next() * duck_[v] * input_[v];
      for (int p = 0; p < 4; p++) {
        tap[p][v] = delay[p][v].Next();
        harmonic_tap[p][v] = harmonic[p][v].Next();
        amount[p][v] = loop[p][v].Next();
        lp_[p][v].set_g_r(lp_[p][v].g() + lp_step[p][v].g,
            lp_[p][v].r() + lp_step[p][v].r);
        bp_[p][v].set_g_r(bp_[p][v].g() + bp_step[p][v].g,
            bp_[p][v].r() + bp_step[p][v].r);
        // Neither tap reads a sample from before the pluck.
        if (float(age_[v]) <= tap[p][v] + 3.0f) {
          amount[p][v] = 0.0f;
        }
      }
    }

    float largest[2] = { 0.0f, 0.0f };
    int broken = 0;

#define COMB(pre, part, voice) \
    { \
      c.Load(0.0f); \
      c.Read(bd, pre * spread_amount_, excitation[voice]); \
      c.InterpolateHermite(c ## part ## voice, tap[part][voice], \
          amount[part][voice] * 0.7f); \
      c.InterpolateHermite(c ## part ## voice, harmonic_tap[part][voice], \
          amount[part][voice] * 0.3f); \
      float acc; \
      c.Write(acc); \
      acc = lp_[part][voice].Process<FILTER_MODE_LOW_PASS>(acc); \
      acc = bp_[part][voice].Process<FILTER_MODE_BAND_PASS_NORMALIZED>(acc); \
      if (!std::isfinite(acc)) { \
        broken |= 1 << voice; \
        acc = 0.0f; \
      } \
      Bound(&acc); \
      largest[voice] = std::max(largest[voice], fabsf(acc)); \
      c.Load(acc); \
      c.Write(c ## part ## voice, 0.0f); \
    }

    // First voice.
    COMB(0, 0, 0);
    COMB(spread_delay_[0], 1, 0);
    COMB(spread_delay_[1], 2, 0);
    COMB(spread_delay_[2], 3, 0);

    // Second voice.
    COMB(0, 0, 1);
    COMB(spread_delay_[0], 1, 1);
    COMB(spread_delay_[1], 2, 1);
    COMB(spread_delay_[2], 3, 1);
#undef COMB

    float narrow[2];
    float wide[2];
    for (int v = 0; v < 2; v++) {
      narrow[v] = gain[v][0].Next() * fade_[v];
      wide[v] = gain[v][1].Next() * fade_[v];
    }

    // Left mix.
    c.Read(c00, narrow[0]);
    c.Read(c10, wide[0]);
    c.Read(c20, narrow[0]);
    c.Read(c30, wide[0]);
    float l_first;
    c.Write(l_first);
    c.Read(c01, wide[1]);
    c.Read(c11, narrow[1]);
    c.Read(c21, wide[1]);
    c.Read(c31, narrow[1]);
    float l_mix;
    c.Write(l_mix, 0.0f);
    last_[0][0] = l_first;
    last_[1][0] = l_mix - l_first;
    click_[0] *= declick;
    in_out->l = l_mix + click_[0];

    // Right mix.
    c.Read(c00, wide[0]);
    c.Read(c10, narrow[0]);
    c.Read(c20, wide[0]);
    c.Read(c30, narrow[0]);
    float r_first;
    c.Write(r_first);
    c.Read(c01, narrow[1]);
    c.Read(c11, wide[1]);
    c.Read(c21, narrow[1]);
    c.Read(c31, wide[1]);
    float r_mix;
    c.Write(r_mix, 0.0f);
    last_[0][1] = r_first;
    last_[1][1] = r_mix - r_first;
    click_[1] *= declick;
    in_out->r = r_mix + click_[1];

    for (int v = 0; v < 2; v++) {
      // The duck, every sample, sounding or not: down at once, back slowly and
      // only when out of the dead band.
      SLOPE(peak_[v], largest[v], 1.0f, release);
      float target = (kDuckEnd - peak_[v]) / (kDuckEnd - kDuckStart);
      CONSTRAIN(target, 0.0f, 1.0f);
      if (target < duck_[v]) {
        duck_[v] = target;
      } else if (target > duck_[v] + kDuckBand) {
        duck_[v] += recovery;
      }
#ifdef TEST
      if (duck_off_) {
        duck_[v] = 1.0f;
      }
#endif  // TEST
      if (age_[v] <= kResonestorMaxComb) {
        ++age_[v];
      }
      // A NaN or infinity was kept out of the line: start the voice afresh.
      if (broken & (1 << v)) {
        Restart(v);
      }
    }

#ifdef TEST
    if (trace_) {
      for (int v = 0; v < 2; v++) {
        for (int p = 0; p < 4; p++) {
          trace_->tap[p][v] = tap[p][v];
          trace_->harmonic[p][v] = harmonic_tap[p][v];
        }
        trace_->duck[v] = duck_[v];
        trace_->excitation[v] = excitation[v];
        trace_->written[v] = largest[v];
        trace_->fade[v] = fade_[v];
      }
      ++trace_;
    }
#endif  // TEST

    ++in_out;
  }
}

// No comb line ever stores a sample over kCombLimit. A Hermite tap between
// such samples may read up to 1.25 times it.
inline void Resonestor::Bound(float* sample) {
#ifdef TEST
  if (fabsf(*sample) > kCombLimit) {
    ++clamped_;
  }
#endif  // TEST
  CONSTRAIN(*sample, -kCombLimit, kCombLimit);
}

}  // namespace beads
