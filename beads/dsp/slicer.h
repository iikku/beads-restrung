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
// Clocked slicer. Keeps track of where each step was recorded in the delay
// line, and plays back the slices picked by the sequencer. Audio is always
// read at its original speed.

#ifndef BEADS_DSP_SLICER_H_
#define BEADS_DSP_SLICER_H_

#include "stmlib/stmlib.h"

#include <algorithm>
#include <cmath>

#include "stmlib/dsp/units.h"

#include "beads/dsp/delay_line.h"
#include "beads/dsp/frame.h"
#include "beads/dsp/slice_clock.h"
#include "beads/dsp/slice_sequencer.h"

namespace beads {

// Steps which have not been recorded yet are replaced by the same ones of a
// previous bar, or beat.
const int kMinFallbackLoop = kStepsPerBeat;

// Folds are the sine of the sample multiplied by this, up to 5 * pi / 2: loud
// samples are folded twice. Quiet ones are amplified by up to 1 + kFoldMakeup.
const float kFoldGain = 12.0f;
const float kFoldLimit = 7.8539816f;
const float kFoldMakeup = 2.0f;

class Slicer {
 public:
  Slicer() { }
  ~Slicer() { }

  // capacity is the size of the delay line, in samples.
  void Init(float sample_rate, int capacity) {
    clock_.Init(sample_rate);
    sequencer_.Init();
    sample_rate_ = sample_rate;
    period_[0] = period_[1] = clock_.period();
    fade_ = int(sample_rate * 0.002f);
    release_ = int(sample_rate * 0.05f);
    // The clock arrives 2.5ms late: see event_delay in beads.cc. Slices start
    // early enough for attacks to be played in full, after the fade-in.
    pre_roll_ = int(sample_rate * 0.0025f) + fade_;
    gate_duration_ = int(sample_rate * 0.005f);
    capacity_ = capacity;
    written_ = 0;
    frozen_ = false;
    recording_ = false;
    recording_step_ = 0;
    recording_start_ = 0;
    recorded_steps_ = 0;
    longest_loop_ = 1;
    loop_ = 1;
    next_event_ = 0;
    gate_ = 0;
    current_ = 0;
    source_ = Slice();
    seam_ = INT64_MIN / 4;
    std::fill(&slice_[0], &slice_[kMaxLoopSteps], Slice());
    std::fill(&voice_[0], &voice_[NUM_VOICES], Voice());
  }

  inline void Mutate() { sequencer_.Mutate(); }
  inline void Restore() { sequencer_.Restore(); }
  inline const SliceClock& clock() const { return clock_; }
  inline int loop() const { return loop_; }
  inline int echo_steps() const { return sequencer_.echo_steps(); }
  // Duration of a step in seconds. The average of two, for swung clocks.
  inline float step_duration() const {
    return 0.5f * (period_[0] + period_[1]) / sample_rate_;
  }

  // The recording must not go on.
  inline bool recording_paused() const {
    return clock_.running() && sequencer_.recording_paused();
  }

  // On during the first step of each beat.
  inline bool beat() const {
    return clock_.running() && clock_.step() % kStepsPerBeat == 0;
  }

  // Called for each sample, after it has been written. Returns the state of
  // the gate output.
  template<typename DelayLineType>
  inline bool Render(
      const DelayLineType* delay_line,
      const SliceParameters& p,
      bool frozen,
      bool external_clock,
      bool pulse,
      bool tap,
      FloatFrame* out) {
    if (!frozen) {
      ++written_;
    }
    if (frozen != frozen_) {
      // The step during which FREEZE changes is incomplete.
      recording_ = false;
      frozen_ = frozen;
      if (!frozen) {
        seam_ = written_ - 1;
      }
    }
    const bool was_running = clock_.running();
    if (clock_.Tick(external_clock, pulse, tap)) {
      StartStep(p);
    } else if (was_running && !clock_.running()) {
      next_event_ = sequencer_.num_events();
      Release(release_);
    }

    while (next_event_ < sequencer_.num_events() &&
           clock_.elapsed() >=
              sequencer_.event(next_event_).time * clock_.period()) {
      StartEvent(sequencer_.event(next_event_));
      ++next_event_;
    }

    for (int i = 0; i < NUM_VOICES; ++i) {
      if (voice_[i].active) {
        RenderVoice(delay_line, i, out);
      }
    }
    if (gate_) {
      --gate_;
    }
    return gate_ != 0;
  }

 private:
  enum { NUM_VOICES = 8 };

  // Positions are numbers of samples written since Init(), so that those of a
  // restored recording are negative.
  struct Slice {
    Slice() : start(0), end(0) { }
    int64_t start;
    int64_t end;
  };

  // A low-pass filter, made of two one-pole filters in a row, or a high-pass
  // filter: a Butterworth of the 4th order, which is steeper but has no resonance
  // either. They close in two halves. Before them, a wavefolder: its amount goes
  // up, then down.
  struct Filter {
    Filter() : active(false), high_pass(false), sweep(0), last(false),
        duration(0), coefficient(1.0f), fold(0.0f),
        fold_increment(0.0f) {
      ratio[0] = ratio[1] = target[0] = target[1] = 1.0f;
      for (int i = 0; i < 4; ++i) {
        state[i].l = state[i].r = 0.0f;
      }
      previous.l = previous.r = folded.l = folded.r = 0.0f;
    }
    bool active;
    bool high_pass;
    int sweep;  // Samples left in this half.
    bool last;
    int duration;
    float coefficient;
    float ratio[2];
    float target[2];
    float fold;
    float fold_increment;
    FloatFrame state[4];
    FloatFrame previous;  // The last sample, and what folding added to it.
    FloatFrame folded;
  };

  struct Voice {
    Voice() : active(false), infinite(false), ringing(false), position(0),
        direction(1), duration(0), tail(0), level(1.0f), gain(0.0f),
        gain_increment(0.0f), next_slice(-1),
        next_steps(0.0f), next_duration(0) { }
    bool active;
    bool infinite;
    bool ringing;  // Fading out slowly, under the next hits.
    int64_t position;
    int direction;
    int duration;  // In samples, until the fade-out.
    int tail;  // In samples: a longer fade-out. 0 if there is none.
    float level;
    float gain;
    float gain_increment;
    Filter filter;
    // What to play when the end of the recording has been reached.
    int next_slice;
    float next_steps;
    int next_duration;
  };

  inline bool Available(const Slice& s) const {
    return s.end > s.start && written_ - s.start < capacity_ - 2 * fade_;
  }

  inline bool AnyAvailable() const {
    for (int i = 0; i < kMaxLoopSteps; ++i) {
      if (Available(slice_[i])) {
        return true;
      }
    }
    return false;
  }

  // The most recent recording of a step of the loop.
  inline const Slice* Find(int index) const {
    const Slice* found = NULL;
    for (int loop = loop_; !found; loop >>= 1) {
      for (int i = index % loop; i < kMaxLoopSteps; i += loop) {
        const Slice* s = &slice_[i];
        if (Available(*s) && (!found || s->start > found->start)) {
          found = s;
        }
      }
      if (loop <= kMinFallbackLoop) {
        break;
      }
    }
    return found;
  }

  // The oldest slice of the loop must still be there when it is played. A loop
  // which is already in use is kept until it really doesn't fit.
  inline int LongestLoop() const {
    int loop = kMaxLoopSteps;
    while (loop > 1) {
      const float margin = loop == longest_loop_ ? 1.5f : 2.0f;
      if ((float(loop) + margin) * clock_.period() <=
          float(capacity_ - 2 * fade_)) {
        break;
      }
      loop >>= 1;
    }
    return loop;
  }

  inline void StartStep(const SliceParameters& p) {
    const int64_t position = written_ - pre_roll_;
    if (recording_ && !clock_.restarted()) {
      slice_[recording_step_].start = recording_start_;
      slice_[recording_step_].end = position;
      recorded_steps_ = std::min(recorded_steps_ + 1, 2 * kStepsPerBeat);
    }
    // The recording may have started again just before the step, inside the slice
    // or where it fades out when it is played in reverse.
    recording_ = !frozen_ && seam_ < position - 3 * fade_;
    period_[1] = period_[0];
    period_[0] = clock_.period();
    recording_step_ = clock_.step();
    recording_start_ = position;

    if (!frozen_) {
      longest_loop_ = LongestLoop();
    } else if (!AnyAvailable() && clock_.period_known()) {
      MapRecording();
    }
    // While frozen, a shorter loop plays the end of the recording.
    loop_ = std::min(longest_loop_, std::max(p.loop, 1));
    sequencer_.set_step_duration(step_duration());
    sequencer_.set_recorded(recorded_steps_ == 2 * kStepsPerBeat);
    sequencer_.StartStep(clock_.step(), loop_, clock_.restarted(), p);
    next_event_ = 0;
  }

  // A recording made without clock, or restored at power-up: cut its end into
  // slices at the current tempo.
  inline void MapRecording() {
    const int length = int(clock_.period() + 0.5f);
    longest_loop_ = kMaxLoopSteps;
    while (longest_loop_ > 1 &&
        longest_loop_ * length >= capacity_ - 2 * fade_) {
      longest_loop_ >>= 1;
    }
    for (int i = 0; i < longest_loop_; ++i) {
      // The end leaves room for a fade-out.
      slice_[i].start = written_ - pre_roll_ - int64_t(longest_loop_ - i) * length;
      slice_[i].end = slice_[i].start + length;
    }
    recorded_steps_ = 2 * kStepsPerBeat;
  }

  inline void Release(int duration) {
    for (int i = 0; i < NUM_VOICES; ++i) {
      FadeOut(&voice_[i], duration);
    }
  }

  inline void FadeOut(Voice* v, int duration) {
    v->next_slice = -1;
    if (v->active) {
      const float increment = -1.0f / float(duration);
      v->gain_increment = std::min(v->gain_increment, increment);
      v->duration = 0;
    }
  }

  // Turns back, and fades out under the next hits. The same audio is never heard
  // twice at the same time, even when slices are played in their original order.
  inline void Ring(Voice* v) {
    if (!v->active || v->ringing) {
      return;
    }
    const int64_t delay = written_ - v->position;
    int64_t room = capacity_;
    if (v->direction > 0) {
      // Going back, the end of the recording comes closer twice as fast.
      room = capacity_ - 3 * fade_ - delay;
      if (!frozen_) {
        room /= 2;
      }
    } else if (frozen_) {
      room = delay - fade_;
    }
    const int tail = int(std::min(int64_t(v->tail), room));
    if (tail <= fade_ || v->gain_increment < 0.0f) {
      FadeOut(v, fade_);
      return;
    }
    v->ringing = true;
    v->direction = -v->direction;
    v->gain_increment = 0.0f;
    FadeOut(v, tail);
  }

  // Before a new hit: at most 3 slices at the same time.
  inline void RingAll() {
    int ringing = 0;
    Voice* quietest = NULL;
    for (int i = 0; i < NUM_VOICES; ++i) {
      Voice* v = &voice_[i];
      Ring(v);
      if (v->active && v->ringing) {
        ++ringing;
        if (!quietest || v->gain < quietest->gain) {
          quietest = v;
        }
      }
    }
    if (ringing > 2) {
      quietest->ringing = false;
      FadeOut(quietest, fade_);
    }
  }

  inline void StartEvent(const SliceEvent& e) {
    const Slice* found = Find(e.slice);
    if (!found) {
      return;
    }
    // A slice which is repeated for longer than a step has just been recorded
    // again. Stay on the old one, unless it is about to be overwritten.
    if (e.again && Available(source_) && (!e.reverse || frozen_ ||
        written_ - source_.end + 2 * (source_.end - source_.start) <
            capacity_ - 2 * fade_)) {
      found = &source_;
    } else if (e.type == SLICE_EVENT_HIT) {
      source_ = *found;
    }

    if (e.type == SLICE_EVENT_HIT) {
      gate_ = gate_duration_;
    }

    // Reversed slices of a step or less go back to the beginning of the slice.
    // Longer ones go from its end to the previous slices.
    float start = e.start;
    if (e.reverse && !e.infinite) {
      start = 1.0f - std::min(e.start + e.duration, 1.0f);
    }

    Voice v = PlanVoice(
        found,
        e.slice,
        start,
        e.infinite ? 1.0f : e.duration,
        e.infinite ? INT32_MAX : int(e.duration * clock_.period()),
        e.reverse,
        e.infinite);
    if (e.type == SLICE_EVENT_CONTINUATION) {
      v.filter = voice_[current_].filter;
      v.tail = voice_[current_].tail;
      v.level = voice_[current_].level;
    } else {
      v.tail = int(e.tail * clock_.period());
      // Tails add up to 2 dB on average.
      v.level = 1.0f - 0.22f * std::min(0.5f * e.tail / e.duration, 1.0f);
      StartFilter(&v.filter, e.shape, e.sweep * clock_.period());
    }

    if (e.type != SLICE_EVENT_HIT) {
      // Just go on, unless the recording has a seam here, or the tempo is not
      // the same as when it was made.
      Voice* c = &voice_[current_];
      const int error = int(c->position - v.position) * v.direction;
      if (c->active && c->gain_increment >= 0.0f && c->infinite &&
          c->direction == v.direction && c->filter.active == v.filter.active &&
          error <= fade_ / 2 && error >= -fade_ / 2) {
        c->duration = std::max(v.duration - error, 0);
        c->next_slice = v.next_slice;
        c->next_steps = v.next_steps;
        c->next_duration = v.next_duration;
        return;
      }
    }
    if (e.type == SLICE_EVENT_CONTINUATION) {
      FadeOut(&voice_[current_], fade_);
    } else if (v.tail) {
      RingAll();
    } else {
      Release(fade_);
    }
    StartVoice(v);
  }

  // From left to right: untouched, a low-pass filter which closes, folds which
  // come and go, a high-pass filter which closes, and what is between them.
  inline void StartFilter(Filter* f, float shape, float duration) const {
    // Fully counter-clockwise, 10 o'clock, 2 o'clock, fully clockwise.
    const float position[] = { 0.02f, 0.3f, 0.7f, 1.0f };
    const float x = std::min(0.5f * shape + 0.5f, 1.0f);
    if (x <= position[0]) {
      return;
    }
    // How closed the filter is at the end, and how much it folds in the middle.
    float closed;
    float fold = 0.0f;
    f->high_pass = x > position[2];
    if (x < position[1]) {
      closed = (x - position[0]) / (position[1] - position[0]);
    } else if (!f->high_pass) {
      fold = (x - position[1]) / (position[2] - position[1]);
      closed = 1.0f - fold;
    } else {
      closed = (x - position[2]) / (position[3] - position[2]);
      fold = 1.0f - closed;
    }

    // The coefficients of the open filter and of the closed one, in semitones:
    // from fully open to 300 Hz, or from 20 Hz to 1.5 kHz.
    const int rate = sample_rate_ > 40000.0f ? 2 : (sample_rate_ > 28000.0f);
    const float low_pass[] = { -44.04f, -49.02f, -56.04f };
    const float high_pass[][2] = {
      { -102.96f, -27.96f }, { -107.94f, -33.04f }, { -114.96f, -40.13f }
    };
    const float open = f->high_pass ? high_pass[rate][0] : 0.0f;
    const float range = f->high_pass
        ? high_pass[rate][1] - open : low_pass[rate];

    f->active = true;
    f->duration = f->sweep = std::max(int(0.5f * duration), 16);
    f->last = false;
    f->coefficient = stmlib::SemitonesToRatio(open);
    // The low-pass filter closes at a constant rate, in octaves. The lows are gone
    // sooner, or most of the slice would still have them.
    const float middle = f->high_pass ? 0.8f : 0.5f;
    f->target[0] = stmlib::SemitonesToRatio(open + range * closed * middle);
    f->target[1] = stmlib::SemitonesToRatio(open + range * closed);
    for (int j = 0; j < 2; ++j) {
      // The exponential of a small number.
      const float y = range * closed * (j ? 1.0f - middle : middle) * \
          0.0577623f / float(f->duration);
      f->ratio[j] = 1.0f + y + 0.5f * y * y;
    }
    f->fold = 0.0f;
    f->fold_increment = std::max(fold, 0.0f) / float(f->duration);
  }

  // What folding adds to a sample: a sine wave of its level.
  static inline float FoldedPart(float x, float gain, float level) {
    float u = std::min(std::max(x * gain, -kFoldLimit), kFoldLimit);
    // In half-turns, then what is left of the last one.
    const int turns = int(u * 0.31830989f + (u < 0.0f ? -0.5f : 0.5f));
    u -= float(turns) * 3.14159265f;
    const float v = u * u;
    const float sine = u * (1.0f + v * (-1.6666667e-1f + v * (8.3333333e-3f + \
        v * (-1.9841270e-4f + v * 2.7557319e-6f))));
    return (turns & 1 ? -level : level) * sine - x;
  }

  // Twice as many samples are folded, against aliasing.
  static inline void Fold(Filter* f, FloatFrame* s) {
    const float gain = kFoldGain * f->fold;
    const float level = (1.0f + kFoldMakeup * f->fold) / gain;
    FloatFrame half;
    half.l = FoldedPart(0.5f * (s->l + f->previous.l), gain, level);
    half.r = FoldedPart(0.5f * (s->r + f->previous.r), gain, level);
    FloatFrame full;
    full.l = FoldedPart(s->l, gain, level);
    full.r = FoldedPart(s->r, gain, level);
    f->previous = *s;
    s->l += 0.5f * half.l + 0.25f * (full.l + f->folded.l);
    s->r += 0.5f * half.r + 0.25f * (full.r + f->folded.r);
    f->folded = full;
  }

  // Two poles. g is the tangent of pi * frequency / sample rate, and k is 1 / Q.
  static inline void HighPass(float g, float k, FloatFrame* state, FloatFrame* s) {
    const float gain = 1.0f / (1.0f + g * (g + k));
    const FloatFrame high = (*s - state[0] * (g + k) - state[1]) * gain;
    const FloatFrame band = high * g + state[0];
    const FloatFrame low = band * g + state[1];
    state[0] = high * g + band;
    state[1] = band * g + low;
    *s = high;
  }

  static inline void ProcessFilter(Filter* f, FloatFrame* s) {
    if (f->sweep) {
      f->coefficient *= f->ratio[f->last];
      f->fold += f->fold_increment;
      if (!--f->sweep) {
        f->coefficient = f->target[f->last];
        if (!f->last) {
          f->last = true;
          f->sweep = f->duration;
          f->fold_increment = -f->fold_increment;
        } else {
          f->fold = 0.0f;
        }
      }
    }
    if (f->fold > 0.0f) {
      Fold(f, s);
    }
    const float c = std::min(f->coefficient, 1.0f);
    if (f->high_pass) {
      HighPass(c, 1.8477591f, &f->state[0], s);
      HighPass(c, 0.7653669f, &f->state[2], s);
      return;
    }
    f->state[0] += (*s - f->state[0]) * c;
    f->state[1] += (f->state[0] - f->state[1]) * c;
    *s = f->state[1];
    if (!f->sweep && c == 1.0f) {
      f->active = false;
    }
  }

  inline void StartVoice(const Voice& v) {
    // Pick the voice closest to its end.
    int index = 0;
    for (int i = 0; i < NUM_VOICES; ++i) {
      if (!voice_[i].active) {
        index = i;
        break;
      } else if (voice_[i].gain < voice_[index].gain) {
        index = i;
      }
    }
    voice_[index] = v;
    current_ = index;
  }

  // start is a fraction of the slice, from its end if reversed. duration is in
  // samples, and limits the time spent on the given number of steps when they
  // were recorded at a slower tempo. The slice must be available.
  inline Voice PlanVoice(
      const Slice* s,
      int slice,
      float start,
      float steps,
      int duration,
      bool reverse,
      bool infinite) const {
    Voice v;
    const float length = float(s->end - s->start);
    v.position = s->start + int64_t((reverse ? 1.0f - start : start) * length);
    v.direction = reverse ? -1 : 1;

    // Go through consecutive steps for as long as they were recorded in a row.
    float available = 1.0f - start;
    float span = 0.0f;
    while (true) {
      const float taken = std::min(steps, available);
      span += taken * float(s->end - s->start);
      steps -= taken;
      if (steps < 0.001f) {
        break;
      }
      slice = sequencer_.NextSlice(slice, reverse);
      const Slice* next = Find(slice);
      if (!next) {
        break;
      }
      if (reverse ? next->end != s->start : next->start != s->end) {
        v.next_slice = slice;
        v.next_steps = steps;
        break;
      }
      s = next;
      available = 1.0f;
    }

    // Last a bit longer than necessary: the next event, if it comes right
    // after this one, will do the fade-out.
    const int recorded = int(span);
    if (v.next_slice >= 0 && duration > recorded) {
      v.next_duration = duration - recorded;
      v.duration = recorded;
    } else {
      v.next_slice = -1;
      v.duration = std::min(duration, recorded) + \
          (reverse && !infinite ? 0 : fade_);
    }
    v.active = true;
    v.infinite = infinite;
    v.gain_increment = 1.0f / float(fade_);
    return v;
  }

  template<typename DelayLineType>
  inline void RenderVoice(
      const DelayLineType* delay_line, int index, FloatFrame* out) {
    Voice* v = &voice_[index];
    const bool fading_out = v->gain_increment < 0.0f;
    if (fading_out && v->direction > 0 &&
        written_ - v->position < 2 * fade_) {
      // Frozen, and close to the end of the recording.
      FadeOut(v, fade_);
    } else if ((v->duration || fading_out) &&
        written_ - v->position > int64_t(capacity_ - 2 * fade_)) {
      // About to be overwritten.
      FadeOut(v, fade_);
    } else if (v->duration) {
      --v->duration;
    } else if (v->gain_increment >= 0.0f) {
      const Voice ended = *v;
      if (ended.next_slice < 0 || !Find(ended.next_slice)) {
        Ring(v);
      } else {
        FadeOut(v, fade_);
        Voice next = PlanVoice(
            Find(ended.next_slice),
            ended.next_slice,
            0.0f,
            ended.next_steps,
            ended.next_duration,
            ended.direction < 0,
            ended.infinite);
        next.filter = ended.filter;
        next.tail = ended.tail;
        next.level = ended.level;
        StartVoice(next);
      }
    }

    v->gain += v->gain_increment;
    if (v->gain >= 1.0f) {
      v->gain = 1.0f;
      v->gain_increment = 0.0f;
    } else if (v->gain <= 0.0f) {
      v->active = false;
      return;
    }

    if (v->direction < 0) {
      --v->position;
    }
    const int64_t delay = written_ - v->position;
    if (delay >= 1 && delay <= capacity_) {
      FloatFrame s = delay_line->template Read<INTERPOLATION_ZOH>(
          int(delay), 0.0f);
      if (v->filter.active) {
        ProcessFilter(&v->filter, &s);
      }
      s *= v->gain * v->level;
      *out += s;
    }
    if (v->direction > 0) {
      ++v->position;
    }
  }

  SliceClock clock_;
  SliceSequencer sequencer_;

  float sample_rate_;
  float period_[2];  // Of the last two steps.
  int fade_;
  int release_;
  int pre_roll_;
  int gate_duration_;
  int capacity_;

  int64_t written_;
  bool frozen_;
  int64_t seam_;  // Where the recording started again, last time.
  bool recording_;
  int recording_step_;
  int64_t recording_start_;
  int recorded_steps_;  // Stops counting after a few beats.
  int longest_loop_;  // What fits in the recording.
  int loop_;
  int next_event_;
  int gate_;
  int current_;  // The last voice started.
  Slice source_;  // The one of the last hit.

  Slice slice_[kMaxLoopSteps];
  Voice voice_[NUM_VOICES];

  DISALLOW_COPY_AND_ASSIGN(Slicer);
};

}  // namespace beads

#endif  // BEADS_DSP_SLICER_H_
