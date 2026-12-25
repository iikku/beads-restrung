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

#include "beads/gain_control.h"

#include <algorithm>
#include <cmath>

#include "stmlib/dsp/dsp.h"

namespace beads {

using namespace std;
using namespace stmlib;

void GainControl::Init(float sample_rate) {
  peak_ = 0.0f;
  one_hertz_ = 1.0f / sample_rate;
}

void GainControl::Process(
    bool active,
    bool left_normalization,
    bool right_normalization,
    const Codec::Frame* in,
    FloatFrame* out,
    size_t size) {
  // Nothing is patched in the module: the converter reads the normalization
  // probe, which must not be recorded.
  if (left_normalization && right_normalization) {
    FloatFrame silence;
    silence.l = 0.0f;
    silence.r = 0.0f;
    fill(&out[0], &out[size], silence);
    peak_ = 0.0f;
    return;
  }
  
  while (size--) {
    int32_t l_int32 = left_normalization ? in->r : in->l;
    int32_t r_int32 = right_normalization ? in->l : in->r;
    
    const float l = static_cast<float>(l_int32) / 2147483648.0f;
    const float r = static_cast<float>(r_int32) / 2147483648.0f;
    
    if (active) {
      const float peak = max(fabsf(l), fabsf(r));
      SLOPE(peak_, peak, 0.1f, 2.0f * one_hertz_);
    }
    
    out->l = l;
    out->r = r;
    
    ++out;
    ++in;
  }
}

}  // namespace beads
