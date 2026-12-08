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
// Host hardware interface.

#ifndef BEADS_TEST_FIRMWARE_STUBS_BEADS_DRIVERS_DEBUG_PORT_H_
#define BEADS_TEST_FIRMWARE_STUBS_BEADS_DRIVERS_DEBUG_PORT_H_

#include <stdint.h>
namespace beads {

// The test bench's side: requests queued for the module, replies received.
struct TestDebugPortState {
  uint8_t requests[8];
  int queued;
  int read;
  uint8_t replies[8];
  int replied;
  void (*on_reply)();
};

inline TestDebugPortState& TestDebugPort() {
  static TestDebugPortState state;
  return state;
}

class DebugPort {
 public:
  void Init() { }
  bool readable() { return TestDebugPort().read < TestDebugPort().queued; }
  uint8_t Read() {
    TestDebugPortState& s = TestDebugPort();
    return s.read < s.queued ? s.requests[s.read++] : 0;
  }
  void Write(uint8_t value) {
    TestDebugPortState& s = TestDebugPort();
    if (s.replied < 8) {
      s.replies[s.replied] = value;
    }
    ++s.replied;
    if (s.on_reply) {
      s.on_reply();
    }
  }
};

}  // namespace beads

#endif  // BEADS_TEST_FIRMWARE_STUBS_BEADS_DRIVERS_DEBUG_PORT_H_
