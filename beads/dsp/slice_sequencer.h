// Copyright 2026 FRACTURE contributors.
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

#include "beads/dsp/slice_clock.h"

namespace beads {

// All bipolar parameters are between -1 and 1, and do nothing around 0.
struct SliceParameters {
  float density;  // 0 to 1. Below 0.5: divisions. Above: patterns.
  float offset;  // 0 to 1: up to one loop.
  float size;  // Duration, reversed when negative. Infinite at both ends.
  float shape;  // Negative: bounces. Positive: ratchets, then stereo leak.
  float fill;  // Negative: drops. Positive: rolls.
  float disorder;  // Negative: neighbouring slices. Positive: any slice.
  float deviation;  // Negative: timing. Positive: duration.
  float swing;
  float evolution;  // Negative: goes back to the base pattern each phrase.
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
  float gain;
  float pan;  // -1 to 1. What one side loses leaks to the other.
  bool infinite;  // Until the next step, which may prolong it.
  bool reverse;
};

class SliceSequencer {
 public:
  SliceSequencer() { }
  ~SliceSequencer() { }

  enum { MAX_EVENTS = 33 };

  void Init();
  void StartStep(int step, int loop, bool restarted, const SliceParameters& p);

  // Changes the pattern now.
  void Mutate();
  // Goes back to the pattern before any mutation.
  void Restore();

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

  void SelectRhythm(float density);
  int CountHits(int phrase_step) const;
  int CountFillHits(int step, float fill, int hits, int* first_step) const;
  float Random(int step, int purpose) const;
  void Loop(int phrase_step, int loop, int offset, bool reverse);
  void Hold();
  void Continue(int loop);
  void StartBounce(float shape, float span);
  void Bounce(float end);

  int rhythm_;
  uint32_t bar_;
  uint32_t generation_[kStepsPerBar];

  // The last hit, when its duration is infinite.
  bool infinite_;
  bool held_;
  bool held_reverse_;
  SliceEventType held_type_;
  int held_slice_;
  float held_position_;  // In steps, at the beginning of the current step.

  // The next bounce of the last hit.
  SliceEvent bounce_;  // Its time may be beyond the end of the step.
  int num_bounces_;
  float bounce_interval_;
  float bounce_ratio_;

  int num_events_;
  SliceEvent event_[MAX_EVENTS];

  DISALLOW_COPY_AND_ASSIGN(SliceSequencer);
};

}  // namespace beads

#endif  // BEADS_DSP_SLICE_SEQUENCER_H_
