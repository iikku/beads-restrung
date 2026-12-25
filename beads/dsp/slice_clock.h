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
// Musical position. A step is a sixteenth note: one pulse of the external
// clock. A step starts on the very sample of its pulse; the smoothed period is
// only used for what happens between two pulses. Without external clock, steps
// follow the tapped tempo.

#ifndef BEADS_DSP_SLICE_CLOCK_H_
#define BEADS_DSP_SLICE_CLOCK_H_

#include "stmlib/stmlib.h"

namespace beads {

const int kStepsPerBeat = 4;
const int kStepsPerBar = 16;
// The longest loop: 16 bars. Steps are counted up to there.
const int kMaxLoopSteps = 256;

class SliceClock {
 public:
  SliceClock() { }
  ~SliceClock() { }

  void Init(float sample_rate) {
    sample_rate_ = sample_rate;
    period_ = sample_rate * 0.125f;  // 120 BPM.
    min_pulse_interval_ = int(sample_rate * 0.01f);
    restart_interval_ = int(sample_rate * 1.5f);
    elapsed_ = 0.0f;
    step_ = 0;
    external_ = false;
    synchronized_ = false;
    period_known_ = true;
    restarted_ = true;
    since_tap_ = kNever;
    num_taps_ = 0;
    tap_period_ = 0.0f;
  }

  // Called for each sample. Returns true when a step starts.
  inline bool Tick(bool external, bool pulse, bool tap) {
    if (external != external_) {
      external_ = external;
      // Wait for the first pulse; or carry on alone at the same tempo.
      synchronized_ = false;
      num_taps_ = 0;
      since_tap_ = kNever;
    }
    elapsed_ += 1.0f;
    if (since_tap_ < kNever) {
      ++since_tap_;
    }
    return external ? TickExternal(pulse) : TickInternal(tap);
  }

  // Whether steps are expected: false when the external clock has stopped.
  inline bool running() const {
    return !external_ || (synchronized_ && elapsed_ <= 2.5f * period_);
  }

  // Whether the current step is not the continuation of the previous one.
  inline bool restarted() const { return restarted_; }
  // Whether the tempo is known, rather than guessed before a second pulse.
  inline bool period_known() const { return period_known_; }
  inline int step() const { return step_; }
  // In samples, since the beginning of the step.
  inline float elapsed() const { return elapsed_; }
  // In samples.
  inline float period() const { return period_; }

 private:
  static const int kNever = 1 << 30;

  inline bool TickExternal(bool pulse) {
    if (!pulse || (synchronized_ && elapsed_ < float(min_pulse_interval_))) {
      return false;
    }
    restarted_ = !synchronized_ || elapsed_ >= float(restart_interval_);
    if (restarted_) {
      // The first pulse after a stop is the first beat.
      period_known_ = false;
      step_ = 0;
    } else {
      const float error = elapsed_ - period_;
      const bool jump = !period_known_ || error > 0.1f * period_ || \
          error < -0.1f * period_;
      period_ += jump ? error : 0.25f * error;
      period_known_ = true;
      step_ = (step_ + 1) % kMaxLoopSteps;
    }
    synchronized_ = true;
    elapsed_ = 0.0f;
    return true;
  }

  inline bool TickInternal(bool tap) {
    period_known_ = true;
    if (tap && Tap()) {
      restarted_ = false;
      return true;
    }
    if (elapsed_ < period_) {
      return false;
    }
    elapsed_ -= period_;
    if (elapsed_ >= period_) {
      elapsed_ = 0.0f;  // The external clock has just been unplugged.
    }
    step_ = (step_ + 1) % kMaxLoopSteps;
    restarted_ = false;
    return true;
  }

  // Taps are quarter notes. Returns true if the tap starts a new beat.
  inline bool Tap() {
    const float interval = float(since_tap_) / float(kStepsPerBeat);
    // From 30 to 400 BPM.
    if (since_tap_ >= int(sample_rate_ * 0.15f) &&
        since_tap_ <= int(sample_rate_ * 2.0f)) {
      if (num_taps_ && interval > 0.8f * tap_period_ &&
          interval < 1.25f * tap_period_) {
        num_taps_ = num_taps_ < 4 ? num_taps_ + 1 : 4;
      } else {
        num_taps_ = 1;
        tap_period_ = interval;
      }
      tap_period_ += (interval - tap_period_) / float(num_taps_);
      period_ = tap_period_;
    } else {
      num_taps_ = 0;
    }
    since_tap_ = 0;

    // Move to the nearest beat. If it has already been played, only the
    // steps to come are moved.
    const float position = float(step_ % kStepsPerBeat) + elapsed_ / period_;
    elapsed_ = 0.0f;
    step_ -= step_ % kStepsPerBeat;
    if (position < 0.5f * float(kStepsPerBeat)) {
      return false;
    }
    step_ = (step_ + kStepsPerBeat) % kMaxLoopSteps;
    return true;
  }

  float sample_rate_;
  float period_;
  float elapsed_;
  int min_pulse_interval_;
  int restart_interval_;
  int step_;
  bool external_;
  bool synchronized_;
  bool period_known_;
  bool restarted_;

  int since_tap_;
  int num_taps_;
  float tap_period_;

  DISALLOW_COPY_AND_ASSIGN(SliceClock);
};

}  // namespace beads

#endif  // BEADS_DSP_SLICE_CLOCK_H_
