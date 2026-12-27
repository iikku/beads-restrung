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
// Decides which slices are played during a step, and when. Knows nothing about
// audio: slices are numbers, durations are in steps.
//
// Random values are a function of the step, of the number of times it has
// mutated, and of what they are used for. Turning a knob up adds changes to a
// pattern without shuffling the previous ones, and turning it back down
// restores the pattern.

#ifndef BEADS_DSP_SLICE_SEQUENCER_H_
#define BEADS_DSP_SLICE_SEQUENCER_H_

#include "stmlib/stmlib.h"

#include <algorithm>

#include "beads/dsp/randomized_parameter.h"
#include "beads/dsp/slice_clock.h"

namespace beads {

// An attenurandomizer and its CV input. When a CV is patched: attenuates it on
// the right, and lets it set the amount of randomness on the left, as in
// RandomizedParameter. Otherwise: a new random value for each hit on the right,
// a slow LFO on the left.
// Where the panel has its mark, and where the original firmware goes from reversed
// to forward grains.
const float kSizeOrigin = 1.0f / 3.0f;

struct SliceModulation {
  float attenuverter;
  float cv;  // 1 for the whole range of the knob.
  bool has_cv;
};

// All bipolar parameters are between -1 and 1, and do nothing around 0, but for
// the shape, which does nothing at -1.
struct SliceParameters {
  float density;  // 0 to 1. Below 0.5: divisions. Above: patterns.
  float order;  // Negative: more recent, by beats. Positive: reorders the bar.
  // 0 to 1. The shortest duration is at kSizeOrigin, and they are reversed below.
  // Compared with the time until the next hit, and infinite at both ends.
  float size;
  float shape;  // Filters and folds during the slice: see SliceEvent.
  // Negative: only reads the end of the loop. Positive: gets stuck on a beat, then
  // stutters.
  float breaks;
  SliceModulation order_modulation;  // Moves by steps, up to one loop.
  SliceModulation size_modulation;
  SliceModulation shape_modulation;
  SliceModulation breaks_modulation;
  int loop;  // The longest loop allowed, in steps: a power of two.
};

enum SliceEventType {
  SLICE_EVENT_HIT,
  // The previous hit goes on during this step.
  SLICE_EVENT_CONTINUATION,
  // There are no hits: the loop goes on during this step.
  SLICE_EVENT_LOOP
};

struct SliceEvent {
  SliceEventType type;
  float time;  // In steps, since the beginning of the step.
  int slice;
  // Position in the slice, from 0 to 1. From its end when played in reverse for
  // an infinite duration.
  float start;
  float duration;  // In steps.
  // In steps. From the next hit, turns back and fades out for this long.
  float tail;
  // Untouched at -1. Then: a low-pass filter closes, folds come and go, and a
  // high-pass filter closes at 1, during this number of steps.
  float shape;
  float sweep;
  bool infinite;  // Until the next step, which may prolong it.
  bool reverse;
  // From the same recording as the previous hit, even if there is a newer one.
  bool again;
};

// Goes smoothly to a new random value once per bar.
class SliceLfo {
 public:
  SliceLfo() { }
  ~SliceLfo() { }

  void Init() {
    step_ = 0;
    from_ = to_ = 0.0f;
  }

  inline void Step() {
    if (step_ == 0) {
      from_ = to_;
      to_ = CenteredUniform();
    }
    step_ = (step_ + 1) % kStepsPerBar;
  }

  inline float value() const {
    const float phase = float(step_ ? step_ : kStepsPerBar) / \
        float(kStepsPerBar);
    return from_ + (to_ - from_) * stmlib::SmoothStep(phase);
  }

 private:
  int step_;
  float from_;
  float to_;

  DISALLOW_COPY_AND_ASSIGN(SliceLfo);
};

class SliceSequencer {
 public:
  SliceSequencer() { }
  ~SliceSequencer() { }

  enum { MAX_EVENTS = 8 };

  void Init();
  void StartStep(int step, int loop, bool restarted, const SliceParameters& p);

  // What comes after this slice, without leaving the part of the loop which is
  // being read.
  inline int NextSlice(int slice, bool reverse) const {
    return window_start_ + (slice + (reverse ? window_ - 1 : 1)) % window_;
  }

  // Whether there is something to get stuck on.
  inline void set_recorded(bool recorded) { recorded_ = recorded; }

  // While stuck, what is repeated must not be recorded over. The recording
  // starts again one step early, for the next slice to be complete.
  inline bool recording_paused() const { return recording_paused_; }

  // In seconds. Limits the rate of the repeats, which would sound like a note.
  inline void set_step_duration(float duration) {
    max_repeats_ = std::max(int(duration * 35.0f), 1);
  }

  // Changes the pattern now.
  void Mutate();
  // Goes back to the pattern before any mutation.
  void Restore();

  // Time between the repeats of the delay, in steps: the busier the rhythm, the
  // shorter.
  int echo_steps() const;

  inline int num_events() const { return num_events_; }
  // Sorted by time.
  inline const SliceEvent& event(int i) const { return event_[i]; }

 private:
  // 1/64, 1/32, 1/16, 1/8, 1/4, 1/2, 1/1, 2/1, silence, then the patterns.
  enum {
    RHYTHM_1_64 = 0,
    RHYTHM_1_32 = 1,
    RHYTHM_1_16 = 2,
    RHYTHM_2_1 = 7,
    RHYTHM_SILENCE = 8,
    RHYTHM_FIRST_PATTERN = 9,
    RHYTHM_LAST_PATTERN = 19,
    NUM_RHYTHMS
  };

  enum Order {
    ORDER_REPEAT,
    ORDER_SWAP,
    ORDER_BACKWARDS,
    ORDER_DOUBLE_SPEED,
    ORDER_SHUFFLE,
    NUM_ORDERS
  };

  void SelectRhythm(float density);
  int CountHits(int long_step) const;
  float Random(int step, int purpose) const;
  void SelectWindow(int loop, float amount);
  void SelectStuckBeat(int long_step, int slice, bool reverse, float amount);
  void RepeatStuckBeat(int step, int loop, float shape);
  void SelectStutter(int step, float size, float amount);
  void Stutter(int long_step, bool looping, float shape);
  void Hit(
      int long_step,
      int hits,
      int slice,
      float size,
      float shape,
      bool stutter);
  int Reorder(int step, int loop, float order) const;
  int Shuffle(int step, int size) const;
  void Loop(int long_step, int slice, bool reverse);
  void Hold();
  int Advance();
  void Continue();

  int rhythm_;
  uint32_t generation_[kStepsPerBar];

  // The last hit, when its duration is infinite.
  bool infinite_;
  bool held_;
  bool held_reverse_;
  SliceEventType held_type_;
  int held_slice_;
  float held_position_;  // In steps, at the beginning of the current step.

  SliceLfo lfo_[4];

  int max_repeats_;  // Per step.

  // Only the end of the loop is read, over and over. In steps: a power of two.
  int window_halvings_;
  int window_;
  int window_start_;

  // The beat which is repeated.
  bool recorded_;
  bool recording_paused_;
  bool stuck_;
  int stuck_slice_;
  int stuck_steps_left_;
  uint32_t stuck_random_;
  const char* stuck_pattern_;
  bool stuck_reverse_;

  // What is left of the stutter. NULL when there is none.
  const char* stutter_pattern_;
  int stutter_slice_;
  float stutter_size_;
  bool stutter_infinite_;

  int num_events_;
  SliceEvent event_[MAX_EVENTS];

  DISALLOW_COPY_AND_ASSIGN(SliceSequencer);
};

}  // namespace beads

#endif  // BEADS_DSP_SLICE_SEQUENCER_H_
