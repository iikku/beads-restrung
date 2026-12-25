// Copyright 2026 Restrung contributors.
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
// -----------------------------------------------------------------------------
//
// Delay which follows the clock. Runs at half the sample rate of the codec, or
// at 24kHz. Each repeat is a bit darker, and saturates softly.

#ifndef BEADS_DSP_FX_ECHO_H_
#define BEADS_DSP_FX_ECHO_H_

#include "stmlib/stmlib.h"

#include <algorithm>
#include <cmath>

#include "stmlib/dsp/dsp.h"
#include "stmlib/dsp/parameter_interpolator.h"

#include "beads/dsp/frame.h"

namespace beads {

class Echo {
 public:
  Echo() { }
  ~Echo() { }

  void Init(float sample_rate) {
    ratio_ = sample_rate > 25000.0f ? 2 : 1;
    sample_rate_ = sample_rate / float(ratio_);
    fade_increment_ = 1.0f / (0.02f * sample_rate_);
    phase_ = 0;
    write_ptr_ = 0;
    delay_ = next_delay_ = wanted_delay_ = 0;
    fade_ = 1.0f;
    feedback_ = level_ = 0.0f;
    std::fill(&buffer_[0], &buffer_[kSize], Item());
    std::fill(&down_[0], &down_[7], Zero());
    std::fill(&up_[0], &up_[4], Zero());
    lp_ = hp_ = Zero();
  }

  // The time between two repeats is a number of steps, or fewer if it doesn't
  // fit.
  void set_time(int steps, float step_duration) {
    const float step = step_duration * sample_rate_;
    const float longest = float(kSize - 1);
    while (steps > 1 && float(steps) * step > longest) {
      --steps;
    }
    float delay = float(steps) * step;
    while (delay > longest) {
      delay *= 0.5f;
    }
    // Ignore the jitter of the clock.
    if (fabsf(delay - float(wanted_delay_)) > 4.0f + 0.002f * delay) {
      wanted_delay_ = std::max(int(delay + 0.5f), 1);
    }
  }

  // In samples, at the internal rate.
  inline int delay() const { return wanted_delay_; }
  inline float sample_rate() const { return sample_rate_; }

  // Adds the repeats to the signal. amount is the position of the knob.
  void Process(float amount, FloatFrame* in_out, size_t size) {
    stmlib::ParameterInterpolator feedback(
        &feedback_, Curve(amount, kFeedback), size);
    stmlib::ParameterInterpolator level(
        &level_, Curve(amount, kLevel), size);
    while (size--) {
      const float g = feedback.Next();
      FloatFrame wet;
      if (ratio_ == 1) {
        wet = Tick(*in_out, g);
      } else {
        for (int i = 6; i > 0; --i) {
          down_[i] = down_[i - 1];
        }
        down_[0] = *in_out;
        if (phase_ == 0) {
          FloatFrame s = (down_[2] + down_[4]) * 9.0f + down_[3] * 16.0f;
          s += (down_[0] + down_[6]) * -1.0f;
          up_[3] = up_[2];
          up_[2] = up_[1];
          up_[1] = up_[0];
          up_[0] = Tick(s * (1.0f / 32.0f), g);
          wet = up_[2];
        } else {
          wet = (up_[1] + up_[2]) * 9.0f + (up_[0] + up_[3]) * -1.0f;
          wet *= 1.0f / 16.0f;
        }
        phase_ ^= 1;
      }
      wet *= level.Next();
      in_out->l = Add(in_out->l, wet.l);
      in_out->r = Add(in_out->r, wet.r);
      ++in_out;
    }
  }

 private:
  enum { kSize = 16384 };

  struct Item {
    Item() : l(0), r(0) { }
    int16_t l;
    int16_t r;
  };

  enum Parameter {
    kFeedback,
    kLevel
  };

  static inline FloatFrame Zero() {
    FloatFrame zero;
    zero.l = zero.r = 0.0f;
    return zero;
  }

  // The tail comes first: a few repeats at 10 o'clock, and just more than 100%
  // at the end.
  static inline float Curve(float x, Parameter p) {
    const float position[] = { 0.0f, 0.3f, 0.5f, 0.8f, 1.0f };
    const float value[2][5] = {
      { 0.0f, 0.35f, 0.6f, 0.88f, 1.08f },
      { 0.0f, 0.5f, 0.7f, 0.85f, 0.9f }
    };
    if (x <= 0.02f) {
      return 0.0f;
    }
    int i = 0;
    while (i < 3 && x > position[i + 1]) {
      ++i;
    }
    const float t = (std::min(x, 1.0f) - position[i]) / \
        (position[i + 1] - position[i]);
    return value[p][i] + (value[p][i + 1] - value[p][i]) * t;
  }

  // Rounds off what is above 0.8, below 1.3.
  static inline float Knee(float x) {
    const float excess = fabsf(x) - 0.8f;
    if (excess <= 0.0f) {
      return x;
    }
    const float y = 0.8f + excess / (1.0f + 2.0f * excess);
    return x < 0.0f ? -y : y;
  }

  // Leaves the signal intact when there is nothing to add to it.
  static inline float Add(float x, float wet) {
    return wet == 0.0f ? x : x + Knee(x + wet) - Knee(x);
  }

  inline FloatFrame Read(int delay) const {
    const Item& item = buffer_[(write_ptr_ - delay) & (kSize - 1)];
    FloatFrame s;
    s.l = float(item.l) * (1.0f / 32768.0f);
    s.r = float(item.r) * (1.0f / 32768.0f);
    return s;
  }

  inline FloatFrame Tick(const FloatFrame& in, float feedback) {
    // Crossfade to a new time, rather than changing the pitch.
    if (fade_ >= 1.0f) {
      delay_ = next_delay_;
      if (wanted_delay_ != delay_) {
        next_delay_ = wanted_delay_;
        fade_ = 0.0f;
      }
    }
    FloatFrame out = Read(next_delay_);
    if (fade_ < 1.0f) {
      const FloatFrame previous = Read(delay_);
      out = previous + (out + previous * -1.0f) * fade_;
      fade_ += fade_increment_;
    }

    lp_ += (out + lp_ * -1.0f) * 0.7f;
    hp_ += (lp_ + hp_ * -1.0f) * 0.005f;
    const FloatFrame s = in + (lp_ + hp_ * -1.0f) * feedback;
    Item* item = &buffer_[write_ptr_];
    item->l = int16_t(stmlib::SoftClip(s.l) * 32767.0f);
    item->r = int16_t(stmlib::SoftClip(s.r) * 32767.0f);
    write_ptr_ = (write_ptr_ + 1) & (kSize - 1);
    return out;
  }

  float sample_rate_;
  int ratio_;
  int phase_;
  int write_ptr_;
  int delay_;
  int next_delay_;
  int wanted_delay_;
  float fade_;
  float fade_increment_;
  float feedback_;
  float level_;
  FloatFrame lp_;
  FloatFrame hp_;
  FloatFrame down_[7];
  FloatFrame up_[4];
  Item buffer_[kSize];

  DISALLOW_COPY_AND_ASSIGN(Echo);
};

}  // namespace beads

#endif  // BEADS_DSP_FX_ECHO_H_
