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
// Host render: the FM drum test, then every processor function in both
// control modes, with all four parameters swept end to end and gates from
// slow clocks down to one-sample triggers. Then the LFO ramp (#90) from a
// fresh module: entering the LFO, re-entering it, and the knobs at power-up.

#define main desktop_test_main
#include "peaks/test/peaks_test.cc"
#undef main

const size_t kBlockSize = 4;
const uint32_t kPotPeriod = 32;
const uint32_t kGatePeriods[] = { kSampleRate / 2, kSampleRate / 9, 211, 2 };

uint16_t Sweep(uint32_t i, uint32_t rate) {
  const uint32_t phase = (i * rate) & 0x1ffff;
  return phase > 65535 ? 131071 - phase : phase;
}

void TestProcessorFunction(ProcessorFunction function, ControlMode mode) {
  char name[64];
  sprintf(name, "peaks_%d_%s.wav", function,
      mode == CONTROL_MODE_FULL ? "full" : "half");
  WavWriter wav_writer(1, kSampleRate, 8);
  wav_writer.Open(name);

  processors[0].Init(0);
  processors[0].set_control_mode(mode);
  processors[0].set_function(function);

  for (uint32_t i = 0; i < kSampleRate * 8; i += kBlockSize) {
    if (i % kPotPeriod == 0) {
      processors[0].set_parameter(0, Sweep(i, 1));
      processors[0].set_parameter(1, Sweep(i, 3));
      processors[0].set_parameter(2, Sweep(i, 7));
      processors[0].set_parameter(3, Sweep(i, 13));
    }
    GateFlags gate_flags[kBlockSize];
    for (size_t j = 0; j < kBlockSize; ++j) {
      const uint32_t t = i + j;
      const uint32_t period = kGatePeriods[(t / kSampleRate) % 4];
      const bool high = t % period < (period + 3) / 4;
      const bool previous = t && (t - 1) % period < (period + 3) / 4;
      gate_flags[j] = peaks::ExtractGateFlags(previous, high);
    }
    int16_t out[kBlockSize];
    processors[0].Process(gate_flags, out, kBlockSize);
    wav_writer.WriteFrames(out, kBlockSize);
  }
}

// Ramp: rising in most samples. Triangle: about half. Stuck: no range.
// Either needs three full cycles: four rising crossings.
const char* LfoShapeName(const int16_t* out, size_t size) {
  int16_t lo = out[0], hi = out[0];
  for (size_t i = 1; i < size; ++i) {
    lo = std::min(lo, out[i]);
    hi = std::max(hi, out[i]);
  }
  if (hi - lo < 1024) return "stuck";
  const int32_t low = lo + (hi - lo) / 4, high = hi - (hi - lo) / 4;
  size_t rising = 0, falling = 0, cycles = 0;
  bool armed = false;
  for (size_t i = 1; i < size; ++i) {
    rising += out[i] > out[i - 1];
    falling += out[i] < out[i - 1];
    if (out[i] < low) {
      armed = true;
    } else if (out[i] > high && armed) {
      armed = false;
      ++cycles;
    }
  }
  if (cycles < 4) return "other";
  if (rising > 9 * falling) return "ramp";
  if (rising < 2 * falling && falling < 2 * rising) return "triangle";
  return "other";
}

// The split-mode LFO knob: 0x3000 is the plain triangle, 0x6000 the ramp.
const uint16_t kLfoRate = 40000;
const uint16_t kLfoTriangle = 0x3000;
const uint16_t kLfoRamp = 0x6000;

const char* RenderLfo(Processors* p, const char* name) {
  const size_t size = kSampleRate * 2;
  static int16_t out[kSampleRate * 2];
  GateFlags gate_flags[kBlockSize] = { 0 };
  for (size_t i = 0; i < size; i += kBlockSize) {
    p->Process(gate_flags, &out[i], kBlockSize);
  }
  WavWriter wav_writer(1, kSampleRate, 2);
  wav_writer.Open(name);
  wav_writer.WriteFrames(out, size);
  return LfoShapeName(out, size);
}

// Each case starts from zeroed memory, like the module at power-up.
Processors* FreshProcessors() {
  static Processors p[3];
  static int n = 0;
  Processors* q = &p[n++];
  q->Init(0);
  q->set_control_mode(CONTROL_MODE_HALF);
  return q;
}

bool TestLfoRamp() {
  bool ok = true;
  const char* shape;

  // First LFO entry since power-up, with the knob already on the ramp.
  Processors* p = FreshProcessors();
  p->set_parameter(0, kLfoRate);
  p->set_parameter(1, kLfoRamp);
  p->set_function(PROCESSOR_FUNCTION_LFO);
  shape = RenderLfo(p, "lfo_ramp_first_entry.wav");
  printf("lfo ramp, first entry: %s\n", shape);
  ok = ok && !strcmp(shape, "ramp");

  // A plain triangle, then FUNCTION round to the LFO with the knob on the ramp.
  p = FreshProcessors();
  p->set_parameter(0, kLfoRate);
  p->set_parameter(1, kLfoTriangle);
  p->set_function(PROCESSOR_FUNCTION_LFO);
  shape = RenderLfo(p, "lfo_triangle.wav");
  printf("lfo plain triangle: %s\n", shape);
  ok = ok && !strcmp(shape, "triangle");
  p->set_function(PROCESSOR_FUNCTION_ENVELOPE);
  p->set_parameter(1, kLfoRamp);
  p->set_function(PROCESSOR_FUNCTION_LFO);
  shape = RenderLfo(p, "lfo_ramp_reentry.wav");
  printf("lfo ramp, re-entry after a triangle: %s\n", shape);
  ok = ok && !strcmp(shape, "ramp");

  // Power-up in the LFO: Ui::Init starts from zeroed knobs, which then rise
  // through Ui::PollPots' filter.
  p = FreshProcessors();
  uint16_t zero[2] = { 0, 0 };
  p->CopyParameters(zero, 2);
  p->set_control_mode(CONTROL_MODE_HALF);
  p->set_function(PROCESSOR_FUNCTION_LFO);
  const int32_t adc[2] = { kLfoRate, kLfoRamp };
  int32_t lp[2] = { 0, 0 }, value[2] = { 0, 0 }, threshold[2] = { 0, 0 };
  GateFlags gate_flags[kBlockSize] = { 0 };
  int16_t out[kBlockSize];
  for (size_t i = 0; i < kSampleRate / 10; i += kBlockSize) {
    for (int k = 0; k < 2; ++k) {
      lp[k] = (adc[k] + lp[k] * 7) >> 3;
      if (lp[k] >= value[k] + threshold[k] ||
          lp[k] <= value[k] - threshold[k] || !threshold[k]) {
        p->set_parameter(k, lp[k]);
        value[k] = lp[k];
        threshold[k] = 1 << (16 - 10);
      }
    }
    p->Process(gate_flags, out, kBlockSize);
  }
  shape = RenderLfo(p, "lfo_ramp_power_up.wav");
  printf("lfo ramp, power-up with the knobs rising: %s\n", shape);
  ok = ok && !strcmp(shape, "ramp");
  return ok;
}

int main(void) {
  TestFMDrum();
  for (int f = 0; f < PROCESSOR_FUNCTION_LAST; ++f) {
    TestProcessorFunction(ProcessorFunction(f), CONTROL_MODE_FULL);
    TestProcessorFunction(ProcessorFunction(f), CONTROL_MODE_HALF);
  }
  return TestLfoRamp() ? 0 : 1;
}
