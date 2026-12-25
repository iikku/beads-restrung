// Copyright 2019 Emilie Gillet.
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
// Converts raw 32-bit data from the codec into a FloatFrame, at a fixed gain of
// 0 dB: full scale on the converter is 1.0. Also responsible for filling in
// right channel data with left channel data (or the opposite) when either
// channel is left unpatched, and for measuring the level shown on the input
// LED.

#ifndef BEADS_GAIN_CONTROL_H_
#define BEADS_GAIN_CONTROL_H_

#include "stmlib/stmlib.h"

#include "beads/drivers/codec.h"
#include "beads/dsp/frame.h"

namespace beads {

class GainControl {
 public:
  GainControl() { }
  ~GainControl() { }
  
  void Init(float sample_rate);
  
  void Process(
      bool active,
      bool left_normalization,
      bool right_normalization,
      const Codec::Frame* in,
      FloatFrame* out,
      size_t size);

  // Full brightness where the recording limiter starts working. With no gain
  // to push the signal beyond the converter's range, 1.0 is never exceeded.
  inline uint8_t vu_meter() const {
    if (peak_ >= 0.95f) {
      return 255;
    } else {
      return uint8_t(192.0f * peak_ * peak_);
    }
  }

 private:
  float peak_;
  float one_hertz_;
  
  DISALLOW_COPY_AND_ASSIGN(GainControl);
};

}  // namespace beads

#endif  // BEADS_GAIN_CONTROL_H_
