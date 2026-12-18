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
// The HAL pieces the pots ADC driver uses, for its host test.

#ifndef BEADS_TEST_POTS_ADC_STUBS_STM32H7XX_HAL_H_
#define BEADS_TEST_POTS_ADC_STUBS_STM32H7XX_HAL_H_

#include <stdint.h>

struct ADC_TypeDef { uint32_t CR; };
struct DMA_Stream_TypeDef { uint32_t CR; };
struct TIM_TypeDef {
  uint32_t SR;
  uint32_t DIER;
};
struct GPIO_TypeDef { uint32_t BSRR; };
struct GPIO_InitTypeDef {
  uint32_t Pin;
  uint32_t Mode;
  uint32_t Pull;
  uint32_t Speed;
};
enum HAL_StatusTypeDef { HAL_OK, HAL_ERROR, HAL_BUSY };
enum HAL_LockTypeDef { HAL_UNLOCKED, HAL_LOCKED };
struct DMA_InitTypeDef {
  uint32_t Request;
  uint32_t Direction;
  uint32_t PeriphInc;
  uint32_t MemInc;
  uint32_t PeriphDataAlignment;
  uint32_t MemDataAlignment;
  uint32_t Mode;
  uint32_t Priority;
  uint32_t FIFOMode;
};
struct DMA_HandleTypeDef {
  DMA_Stream_TypeDef* Instance;
  DMA_InitTypeDef Init;
  void* Parent;
};
struct ADC_OversamplingTypeDef {
  uint32_t Ratio;
  uint32_t RightBitShift;
  uint32_t TriggeredMode;
  uint32_t OversamplingStopReset;
};
struct ADC_InitTypeDef {
  uint32_t ClockPrescaler;
  uint32_t Resolution;
  uint32_t ScanConvMode;
  uint32_t EOCSelection;
  uint32_t LowPowerAutoWait;
  uint32_t ContinuousConvMode;
  uint32_t NbrOfConversion;
  uint32_t DiscontinuousConvMode;
  uint32_t NbrOfDiscConversion;
  uint32_t ExternalTrigConv;
  uint32_t ExternalTrigConvEdge;
  uint32_t ConversionDataManagement;
  uint32_t Overrun;
  uint32_t LeftBitShift;
  uint32_t OversamplingMode;
  ADC_OversamplingTypeDef Oversampling;
};
struct ADC_HandleTypeDef {
  ADC_TypeDef* Instance;
  ADC_InitTypeDef Init;
  DMA_HandleTypeDef* DMA_Handle;
  HAL_LockTypeDef Lock;
};
struct ADC_ChannelConfTypeDef {
  uint32_t Channel;
  uint32_t Rank;
  uint32_t SamplingTime;
  uint32_t SingleDiff;
  uint32_t OffsetNumber;
  uint32_t Offset;
};
struct TIM_Base_InitTypeDef {
  uint32_t Prescaler;
  uint32_t CounterMode;
  uint32_t Period;
  uint32_t ClockDivision;
  uint32_t RepetitionCounter;
  uint32_t AutoReloadPreload;
};
struct TIM_HandleTypeDef {
  TIM_TypeDef* Instance;
  TIM_Base_InitTypeDef Init;
  DMA_HandleTypeDef* hdma[7];
};
struct TIM_ClockConfigTypeDef { uint32_t ClockSource; };
struct TIM_MasterConfigTypeDef {
  uint32_t MasterOutputTrigger;
  uint32_t MasterOutputTrigger2;
  uint32_t MasterSlaveMode;
};
struct TIM_BreakDeadTimeConfigTypeDef {
  uint32_t OffStateRunMode;
  uint32_t OffStateIDLEMode;
  uint32_t LockLevel;
  uint32_t DeadTime;
  uint32_t BreakState;
  uint32_t BreakPolarity;
  uint32_t BreakFilter;
  uint32_t Break2State;
  uint32_t Break2Polarity;
  uint32_t Break2Filter;
  uint32_t AutomaticOutput;
};

enum {
  ADC_CLOCK_ASYNC_DIV4, ADC_CLOCK_ASYNC_DIV8, ADC_RESOLUTION_16B,
  ADC_SCAN_ENABLE, ADC_SCAN_DISABLE, ADC_EOC_SINGLE_CONV, ADC_SOFTWARE_START,
  ADC_EXTERNALTRIG_T8_TRGO, ADC_EXTERNALTRIGCONVEDGE_NONE,
  ADC_EXTERNALTRIGCONVEDGE_RISING, ADC_CONVERSIONDATA_DMA_CIRCULAR,
  ADC_OVR_DATA_PRESERVED, ADC_LEFTBITSHIFT_NONE, ADC_RIGHTBITSHIFT_2,
  ADC_RIGHTBITSHIFT_3, ADC_TRIGGEREDMODE_SINGLE_TRIGGER,
  ADC_REGOVERSAMPLING_CONTINUED_MODE, ADC_CHANNEL_1, ADC_CHANNEL_3,
  ADC_CHANNEL_4, ADC_CHANNEL_7, ADC_CHANNEL_18, ADC_CHANNEL_19,
  ADC_REGULAR_RANK_1, ADC_REGULAR_RANK_2, ADC_REGULAR_RANK_3,
  ADC_REGULAR_RANK_4, ADC_REGULAR_RANK_5, ADC_SAMPLETIME_32CYCLES_5,
  ADC_SINGLE_ENDED, ADC_OFFSET_NONE, ADC_CALIB_OFFSET_LINEARITY,
  DMA_REQUEST_ADC2, DMA_REQUEST_ADC3, DMA_REQUEST_TIM8_UP,
  DMA_PERIPH_TO_MEMORY, DMA_MEMORY_TO_PERIPH, DMA_PINC_DISABLE,
  DMA_MINC_ENABLE, DMA_PDATAALIGN_HALFWORD, DMA_MDATAALIGN_HALFWORD,
  DMA_PDATAALIGN_WORD, DMA_MDATAALIGN_WORD, DMA_CIRCULAR, DMA_PRIORITY_LOW,
  DMA_FIFOMODE_DISABLE, TIM_CLOCKSOURCE_INTERNAL, TIM_TRGO_OC1,
  TIM_TRGO2_RESET, TIM_MASTERSLAVEMODE_DISABLE, TIM_OSSR_DISABLE,
  TIM_OSSI_DISABLE, TIM_LOCKLEVEL_OFF, TIM_BREAK_DISABLE,
  TIM_BREAKPOLARITY_HIGH, TIM_BREAK2_DISABLE, TIM_BREAK2POLARITY_HIGH,
  TIM_AUTOMATICOUTPUT_DISABLE, TIM_COUNTERMODE_UP, TIM_CLOCKDIVISION_DIV1,
  TIM_AUTORELOAD_PRELOAD_DISABLE, TIM_DMA_ID_UPDATE, GPIO_MODE_ANALOG,
  GPIO_MODE_OUTPUT_PP, GPIO_NOPULL, GPIO_SPEED_FREQ_LOW,
  SYSCFG_SWITCH_PC3, SYSCFG_SWITCH_PC3_OPEN, TIM8_UP_TIM13_IRQn, REV_ID_Y
};

#define DISABLE 0
#define ENABLE 1
#define RESET 0
#define TIM_FLAG_UPDATE 1U
#define TIM_IT_UPDATE 1U
#define TIM_DMA_UPDATE (1U << 8)
#define GPIO_PIN_3 (1U << 3)
#define GPIO_PIN_4 (1U << 4)
#define GPIO_PIN_5 (1U << 5)
#define GPIO_PIN_6 (1U << 6)
#define GPIO_PIN_7 (1U << 7)
#define GPIO_PIN_8 (1U << 8)
#define GPIO_PIN_9 (1U << 9)
#define GPIO_PIN_10 (1U << 10)

extern ADC_TypeDef fake_adc2;
extern ADC_TypeDef fake_adc3;
extern TIM_TypeDef fake_tim8;
extern GPIO_TypeDef fake_gpio[4];
extern DMA_Stream_TypeDef fake_dma_stream[3];
#define ADC2 (&fake_adc2)
#define ADC3 (&fake_adc3)
#define TIM8 (&fake_tim8)
#define GPIOA (&fake_gpio[0])
#define GPIOC (&fake_gpio[1])
#define GPIOD (&fake_gpio[2])
#define DMA1_Stream3 (&fake_dma_stream[0])
#define DMA1_Stream4 (&fake_dma_stream[1])
#define DMA1_Stream5 (&fake_dma_stream[2])

#define __HAL_LINKDMA(handle, field, dma) \
  do { (handle)->field = &(dma); (dma).Parent = (handle); } while (0)
#define __HAL_RCC_TIM8_CLK_ENABLE() ((void)0)
#define __HAL_TIM_ENABLE_DMA(handle, dma) ((handle)->Instance->DIER |= (dma))
#define __HAL_TIM_GET_FLAG(handle, flag) ((handle)->Instance->SR & (flag))
#define __HAL_TIM_CLEAR_IT(handle, it) ((handle)->Instance->SR &= ~(it))

uint32_t HAL_GetREVID();
uint32_t HAL_RCC_GetPCLK2Freq();
void HAL_SYSCFG_AnalogSwitchConfig(uint32_t, uint32_t);
void HAL_GPIO_Init(GPIO_TypeDef*, GPIO_InitTypeDef*);
void HAL_NVIC_SetPriority(int, uint32_t, uint32_t);
void HAL_NVIC_EnableIRQ(int);
HAL_StatusTypeDef HAL_ADC_Init(ADC_HandleTypeDef*);
HAL_StatusTypeDef HAL_ADC_ConfigChannel(
    ADC_HandleTypeDef*, ADC_ChannelConfTypeDef*);
HAL_StatusTypeDef HAL_ADCEx_Calibration_Start(
    ADC_HandleTypeDef*, uint32_t, uint32_t);
HAL_StatusTypeDef HAL_ADC_Start_DMA(ADC_HandleTypeDef*, uint32_t*, uint32_t);
HAL_StatusTypeDef HAL_ADC_Stop_DMA(ADC_HandleTypeDef*);
HAL_StatusTypeDef HAL_DMA_Init(DMA_HandleTypeDef*);
HAL_StatusTypeDef HAL_DMA_Start(
    DMA_HandleTypeDef*, uint32_t, uint32_t, uint32_t);
HAL_StatusTypeDef HAL_TIM_Base_Init(TIM_HandleTypeDef*);
HAL_StatusTypeDef HAL_TIM_Base_Start_IT(TIM_HandleTypeDef*);
HAL_StatusTypeDef HAL_TIM_Base_Stop_IT(TIM_HandleTypeDef*);
HAL_StatusTypeDef HAL_TIM_ConfigClockSource(
    TIM_HandleTypeDef*, TIM_ClockConfigTypeDef*);
HAL_StatusTypeDef HAL_TIMEx_MasterConfigSynchronization(
    TIM_HandleTypeDef*, TIM_MasterConfigTypeDef*);
HAL_StatusTypeDef HAL_TIMEx_ConfigBreakDeadTime(
    TIM_HandleTypeDef*, TIM_BreakDeadTimeConfigTypeDef*);

#endif  // BEADS_TEST_POTS_ADC_STUBS_STM32H7XX_HAL_H_
