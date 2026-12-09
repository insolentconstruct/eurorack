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
// DWT capture storage and the timed spectral frames.

#include "beads/dwt_calibration.h"

#ifdef DWT_CALIBRATION
namespace beads {
namespace dwt_calibration {

volatile Stats stats __attribute__((section(".dwt_calibration"), aligned(8)));

}  // namespace dwt_calibration

// The spectral engine's main-loop frames, timed per channel. Defined here so
// that the release build's phase_vocoder.cc keeps its line numbers.
void PhaseVocoder::Buffer() {
  const size_t ready = stft_[0].ready();
  for (int32_t i = 0; i < num_channels_; ++i) {
    dwt_calibration::FrameTimer calibration_frame(stft_[i].done());
    stft_[i].Buffer(ready);
    calibration_frame.Stop(i, stft_[i].ready(), stft_[i].done());
  }
}

}  // namespace beads
#endif  // DWT_CALIBRATION
