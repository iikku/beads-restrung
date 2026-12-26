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
// Optional build (-DLOAD_METER): shows on the LEDs how much of the time between
// two blocks of audio is spent processing them, interruptions included.

#ifndef BEADS_LOAD_METER_H_
#define BEADS_LOAD_METER_H_

#ifdef LOAD_METER

#include <stm32h7xx_hal.h>

namespace beads {
namespace load_meter {

const uint32_t kBlockRate = 4000;
const uint32_t kBudget = F_CPU / kBlockRate;  // In cycles.
const uint32_t kPeakHold = kBlockRate / 2;  // In blocks.
const uint32_t kMissedHold = 2 * kBlockRate;

struct State {
  uint32_t start;
  uint32_t peak;  // In cycles.
  uint32_t peak_age;
  uint32_t missed;  // Blocks left before forgetting the last missed deadline.
};

extern volatile State state;

inline void Init() {
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  *reinterpret_cast<volatile uint32_t*>(0xe0001fb0) = 0xc5acce55;  // Unlock.
  DWT->CYCCNT = 0;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

class Callback {
 public:
  Callback() {
    const uint32_t now = DWT->CYCCNT;
    // Late by half a block or more. Not when the codec has been stopped.
    const uint32_t interval = now - state.start;
    late_ = interval > kBudget * 3 / 2 && interval < kBudget * 16;
    state.start = now;
  }
  ~Callback() {
    const uint32_t elapsed = DWT->CYCCNT - state.start;
    if (elapsed >= state.peak || state.peak_age >= kPeakHold) {
      state.peak = elapsed;
      state.peak_age = 0;
    } else {
      state.peak_age = state.peak_age + 1;
    }
    if (late_ || elapsed > kBudget) {
      state.missed = kMissedHold;
    } else if (state.missed) {
      state.missed = state.missed - 1;
    }
  }

 private:
  bool late_;

  DISALLOW_COPY_AND_ASSIGN(Callback);
};

inline uint32_t percentage() { return state.peak / (kBudget / 100); }
inline bool missed() { return state.missed != 0; }

}  // namespace load_meter
}  // namespace beads

#endif  // LOAD_METER

#endif  // BEADS_LOAD_METER_H_
