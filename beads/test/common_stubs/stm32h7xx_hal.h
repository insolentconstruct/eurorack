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
// GPIO and flash operations for UI tests.

#ifndef BEADS_TEST_COMMON_STUBS_STM32H7XX_HAL_H_
#define BEADS_TEST_COMMON_STUBS_STM32H7XX_HAL_H_

#include <stdint.h>
#include <cstring>

#include "beads/test/flash_stub.h"

struct GPIO_TypeDef { };
struct TIM_TypeDef {
  uint32_t CCR1;
  uint32_t CCR2;
  uint32_t CCR3;
  uint32_t CCR4;
};
extern TIM_TypeDef test_tim[3];
#define TIM1 (&test_tim[0])
#define TIM3 (&test_tim[1])
#define TIM4 (&test_tim[2])
struct GPIO_InitTypeDef {
  uint32_t Mode;
  uint32_t Pull;
  uint32_t Pin;
};
struct FLASH_EraseInitTypeDef {
  uint32_t TypeErase;
  uint32_t Banks;
  uint32_t Sector;
  uint32_t NbSectors;
  uint32_t VoltageRange;
};
extern bool test_down[4];
extern uint32_t test_writes;
// Power loss: flash operations left before it (-1: never) and the erases done.
// Function statics, so every program shares one definition.
inline int& TestFlashBudget() {
  static int budget = -1;
  return budget;
}
inline uint32_t& TestFlashErases() {
  static uint32_t erases = 0;
  return erases;
}
// Erase cut modes: skip (0), damage the first word (1), erase past the
// first word (2), or erase past the first 4 KB (3).
inline int& TestFlashTear() {
  static int tear = 0;
  return tear;
}
inline bool TestFlashOperation() {
  int& budget = TestFlashBudget();
  if (budget == 0) {
    return false;
  }
  if (budget > 0) {
    --budget;
  }
  return true;
}
inline int& TestGpioLowOnce() {
  static int pin = -1;
  return pin;
}
inline int& TestGpioHighOnce() {
  static int pin = -1;
  return pin;
}
inline int HAL_GPIO_ReadPin(GPIO_TypeDef*, uint16_t pin) {
  if (pin == TestGpioLowOnce()) {
    TestGpioLowOnce() = -1;
    return 0;
  }
  if (pin == TestGpioHighOnce()) {
    TestGpioHighOnce() = -1;
    return 1;
  }
  return !test_down[pin];
}
inline void HAL_GPIO_Init(GPIO_TypeDef*, GPIO_InitTypeDef*) { }
inline void HAL_FLASH_Unlock() { }
inline void HAL_FLASH_Lock() { }
// Operations that fail without touching flash, and erases that report
// success but leave the sector as it was.
inline int& TestFlashFailures() {
  static int failures = 0;
  return failures;
}
inline int& TestFlashStuckErases() {
  static int stuck = 0;
  return stuck;
}
// Programs onto flash that isn't blank: an uncorrectable ECC error on the
// chip.
inline uint32_t& TestFlashOverwrites() {
  static uint32_t overwrites = 0;
  return overwrites;
}
inline uint32_t& TestFlashRefusals() {
  static uint32_t refusals = 0;
  return refusals;
}
inline bool TestFlashRefused() {
  if (TestFlashErrors()) {
    TestFlashErrors() = 0;
    ++TestFlashRefusals();
    return true;
  }
  if (TestFlashFailures() > 0) {
    --TestFlashFailures();
    ++TestFlashRefusals();
    return true;
  }
  return false;
}
inline int HAL_FLASHEx_Erase(FLASH_EraseInitTypeDef* e, uint32_t*) {
  if (TestFlashRefused()) {
    return 1;
  }
  if (!TestFlashOperation()) {
    const uint32_t start = TestFlashSectorStart(e->Banks, e->Sector);
    if (TestFlashTear() == 3) {
      TestFlashExpose(true);
      memset(reinterpret_cast<void*>(start + 4096), 255, 0x20000 - 4096);
      TestFlashErased(start + 4096, 0x20000 - 4096);
      TestFlashExpose(false);
      TestFlashDamage(start + 4096);
      TestFlashTear() = 0;
      return 1;
    }
    if (TestFlashTear() == 2) {
      TestFlashExpose(true);
      memset(reinterpret_cast<void*>(start + 32), 255, 0x20000 - 32);
      TestFlashErased(start + 32, 0x20000 - 32);
      TestFlashExpose(false);
      TestFlashDamage(start + 0x10000);
    }
    if (TestFlashTear()) {
      TestFlashDamage(start);
      TestFlashTear() = 0;
    }
    return 1;
  }
  ++TestFlashErases();
  if (TestFlashStuckErases() > 0) {
    --TestFlashStuckErases();
    return 0;
  }
  if (TestFlash().during_erase && e->Banks == 1) {  // FLASH_BANK_2
    FLASH->CR2 |= FLASH_CR_SER;
    FLASH->SR2 |= FLASH_SR_QW;
    TestFlash().during_erase();
    FLASH->SR2 &= ~FLASH_SR_QW;
    FLASH->CR2 &= ~FLASH_CR_SER;
  }
  const uint32_t start = TestFlashSectorStart(e->Banks, e->Sector);
  TestFlashBeginOperation();
  const uint32_t word = TestFlash().partial_erase_word;
  if (word >= start && word < start + 0x20000 * e->NbSectors) {
    uint8_t* bytes = reinterpret_cast<uint8_t*>(word);
    for (int i = 0; i < 32; ++i) {
      bytes[i] |= uint8_t(0x55 ^ i);
    }
    TestFlash().partial_erase_word = 0;
    TestFlashBudget() = 0;
    TestFlashEndOperation();
    return 1;
  }
  memset(reinterpret_cast<void*>(start), 255, 0x20000 * e->NbSectors);
  TestFlashErased(start, 0x20000 * e->NbSectors);
  TestFlashEndOperation();
  return 0;
}
inline int HAL_FLASH_Program(int, uint32_t address, uint64_t source) {
  if (TestFlashRefused() ||
      (TestFlash().refused_word && address == TestFlash().refused_word) ||
      (TestFlash().refuses && TestFlash().refuses(address))) {
    return 1;
  }
  if (!TestFlashOperation()) {
    if (TestFlashTear()) {
      TestFlashExpose(true);
      uint8_t* dst = reinterpret_cast<uint8_t*>(uintptr_t(address));
      const uint8_t* src = reinterpret_cast<const uint8_t*>(uintptr_t(source));
      for (int i = 0; i < 16; ++i) {
        dst[i] &= src[i];
      }
      TestFlashExpose(false);
      TestFlashDamage(address);
      TestFlashTear() = 0;
    }
    return 1;
  }
  ++test_writes;
  uint8_t* dst = reinterpret_cast<uint8_t*>(uintptr_t(address));
  uint8_t* src = reinterpret_cast<uint8_t*>(uintptr_t(source));
  bool blank = true;
  TestFlashBeginOperation();
  for (int i = 0; i < 32; ++i) {
    blank = blank && dst[i] == 0xff;
    dst[i] &= src[i];
  }
  // A bit flipped, so the word reads back wrong whatever it held.
  if (TestFlash().miswritten_word && address == TestFlash().miswritten_word) {
    dst[0] ^= 1;
  }
  TestFlashEndOperation();
  if (!blank) {
    ++TestFlashOverwrites();
  }
  return 0;
}
inline void HAL_IncTick() { }
// The NVIC's priority, enable and pending state of each interrupt.
struct TestIrq {
  uint32_t priority;
  bool enabled;
  bool pending;
};
inline TestIrq* TestIrqs() {
  static TestIrq irqs[150];
  return irqs;
}
inline void HAL_NVIC_SetPriority(int irq, uint32_t priority, uint32_t) {
  if (irq >= 0) {
    TestIrqs()[irq].priority = priority;
  }
}
inline void HAL_NVIC_EnableIRQ(int irq) {
  if (irq >= 0) {
    TestIrqs()[irq].enabled = true;
  }
}
inline void HAL_NVIC_SetPendingIRQ(int irq) {
  if (irq >= 0) {
    TestIrqs()[irq].pending = true;
  }
}
#define TIM7_IRQn 55
#define HAL_OK 0
#define GPIO_MODE_INPUT 0
#define GPIO_PULLUP 0
#define FLASH_TYPEERASE_SECTORS 0
#define FLASH_BANK_1 0
#define FLASH_BANK_2 1
#define FLASH_VOLTAGE_RANGE_4 0
#define FLASH_TYPEPROGRAM_FLASHWORD 0

#endif  // BEADS_TEST_COMMON_STUBS_STM32H7XX_HAL_H_
