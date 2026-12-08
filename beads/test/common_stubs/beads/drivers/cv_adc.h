// Copyright 2018 Fred's Lab and Mutable Instruments.
//
// Author: Emilie Gillet (emilie.o.gillet@gmail.com)
// Author: Frédéric Meslin (fred@fredslab.net)
// Author: Oliver Rockstedt (info@sourcebox.de)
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
// Host hardware interface.

#ifndef BEADS_TEST_COMMON_STUBS_BEADS_DRIVERS_CV_ADC_H_
#define BEADS_TEST_COMMON_STUBS_BEADS_DRIVERS_CV_ADC_H_

#include <stdint.h>

namespace beads {

enum CvAdcChannel {
  CV_ADC_CHANNEL_ASSIGN,
  CV_ADC_CHANNEL_DENSITY,
  CV_ADC_CHANNEL_PITCH,
  CV_ADC_CHANNEL_TIME,
  CV_ADC_CHANNEL_SIZE,
  CV_ADC_CHANNEL_SHAPE,
  CV_ADC_CHANNEL_LAST
};

class CvAdc {
 public:
  bool Init() { return true; }
  void DeInit() { }
  void Convert() { }
  uint16_t value(CvAdcChannel c) const { return values_[c]; }
  float float_value(CvAdcChannel c) const {
    return float(values_[c]) / 65536.0f;
  }
  const uint16_t* values() { return values_; }
  bool calibrated() const { return calibrated_; }
  static inline bool calibrated_ = true;
  static uint16_t values_[CV_ADC_CHANNEL_LAST];
};

}  // namespace beads

#endif  // BEADS_TEST_COMMON_STUBS_BEADS_DRIVERS_CV_ADC_H_
