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
// The knob converters' real driver with a fake HAL whose calibration can fail.

#include "beads/drivers/pots_adc.h"

#include "beads/test/test_checker.h"
#include "beads/test/test_fpu.h"

using namespace beads;

ADC_TypeDef fake_adc2;
ADC_TypeDef fake_adc3;
TIM_TypeDef fake_tim8;
GPIO_TypeDef fake_gpio[4];
DMA_Stream_TypeDef fake_dma_stream[3];

// The stock loop never ends on a dead converter: give up well past the bound.
const int kHangAttempts = 1000;
const uint16_t kConverted = 1234;

static ADC_TypeDef* failing;
static int attempts[2];
static int conversions[2];

static int Index(ADC_HandleTypeDef* adc) {
  return adc->Instance == ADC2 ? 0 : 1;
}

uint32_t HAL_GetREVID() { return 0x2003; }
uint32_t HAL_RCC_GetPCLK2Freq() { return 120000000; }
void HAL_SYSCFG_AnalogSwitchConfig(uint32_t, uint32_t) { }
void HAL_GPIO_Init(GPIO_TypeDef*, GPIO_InitTypeDef*) { }
void HAL_NVIC_SetPriority(int, uint32_t, uint32_t) { }
void HAL_NVIC_EnableIRQ(int) { }
HAL_StatusTypeDef HAL_ADC_Init(ADC_HandleTypeDef* adc) {
  adc->Lock = HAL_UNLOCKED;
  return HAL_OK;
}
HAL_StatusTypeDef HAL_ADC_ConfigChannel(
    ADC_HandleTypeDef*, ADC_ChannelConfTypeDef*) {
  return HAL_OK;
}

HAL_StatusTypeDef HAL_ADCEx_Calibration_Start(
    ADC_HandleTypeDef* adc, uint32_t, uint32_t) {
  int& n = attempts[Index(adc)];
  ++n;
  return adc->Instance == failing && n < kHangAttempts ? HAL_ERROR : HAL_OK;
}

// As the HAL does, a locked converter is refused before its enable wait.
HAL_StatusTypeDef HAL_ADC_Start_DMA(
    ADC_HandleTypeDef* adc, uint32_t* data, uint32_t size) {
  if (adc->Lock == HAL_LOCKED) {
    return HAL_BUSY;
  }
  ++conversions[Index(adc)];
  uint16_t* values = reinterpret_cast<uint16_t*>(data);
  for (uint32_t i = 0; i < size; ++i) {
    values[i] = kConverted;
  }
  return HAL_OK;
}

HAL_StatusTypeDef HAL_ADC_Stop_DMA(ADC_HandleTypeDef*) { return HAL_OK; }
HAL_StatusTypeDef HAL_DMA_Init(DMA_HandleTypeDef*) { return HAL_OK; }
HAL_StatusTypeDef HAL_DMA_Start(
    DMA_HandleTypeDef*, uint32_t, uint32_t, uint32_t) {
  return HAL_OK;
}
HAL_StatusTypeDef HAL_TIM_Base_Init(TIM_HandleTypeDef*) { return HAL_OK; }
HAL_StatusTypeDef HAL_TIM_Base_Start_IT(TIM_HandleTypeDef*) { return HAL_OK; }
HAL_StatusTypeDef HAL_TIM_Base_Stop_IT(TIM_HandleTypeDef*) { return HAL_OK; }
HAL_StatusTypeDef HAL_TIM_ConfigClockSource(
    TIM_HandleTypeDef*, TIM_ClockConfigTypeDef*) {
  return HAL_OK;
}
HAL_StatusTypeDef HAL_TIMEx_MasterConfigSynchronization(
    TIM_HandleTypeDef*, TIM_MasterConfigTypeDef*) {
  return HAL_OK;
}
HAL_StatusTypeDef HAL_TIMEx_ConfigBreakDeadTime(
    TIM_HandleTypeDef*, TIM_BreakDeadTimeConfigTypeDef*) {
  return HAL_OK;
}

static bool Reads(
    const PotsAdc& pots, int first, int last, uint16_t value) {
  for (int i = first; i < last; ++i) {
    if (pots.value(PotsAdcChannel(i)) != value) {
      return false;
    }
  }
  return true;
}

// A converter that never calibrates gives up after three attempts; its knobs
// hold mid-scale and it never starts, while the other one converts.
void TestKnobCalibrationBounded() {
  test_checker.Start("TestKnobCalibrationBounded");
  const int direct = POTS_ADC_CHANNEL_FIRST_DIRECT_CHANNEL;
  const int last = POTS_ADC_CHANNEL_LAST;
  ADC_TypeDef* const cases[] = { NULL, ADC2, ADC3 };
  for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); ++c) {
    failing = cases[c];
    attempts[0] = attempts[1] = 0;
    conversions[0] = conversions[1] = 0;
    PotsAdc pots;
    CHECK(pots.Init());
    CHECK(attempts[0] == (failing == ADC2 ? 3 : 1));
    CHECK(attempts[1] == (failing == ADC3 ? 3 : 1));
    pots.Convert();
    pots.StartMuxedPotsConversion();
    CHECK(conversions[0] == (failing == ADC2 ? 0 : 1));
    CHECK(conversions[1] == (failing == ADC3 ? 0 : 1));
    CHECK(Reads(pots, direct, last, failing == ADC2 ? 32768 : kConverted));
    CHECK(Reads(pots, 0, direct, failing == ADC3 ? 32768 : kConverted));
  }
}

int main() {
  InitTestFpu();
  TestKnobCalibrationBounded();
  printf("Pots ADC: 1 test, %d failures\n", test_checker.failures());
  return test_checker.failures() ? 1 : 0;
}
