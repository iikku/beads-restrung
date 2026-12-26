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
// Decides which slices are played during a step, and when.

#include "beads/dsp/slice_sequencer.h"

#include <algorithm>
#include <cmath>

#include "stmlib/dsp/units.h"

namespace beads {

using namespace std;
using namespace stmlib;

const float kDeadZone = 0.05f;

// The duration is infinite beyond this point of either side of SIZE.
const float kInfiniteSize = 0.94f;

// First step on the left.
const char* const kPatterns[] = {
  "x....x....x.....",  // Euclidean 3
  "x..x..x...x.x...",  // Son clave 3-2
  "x..x...x..x.x...",  // Rumba clave 3-2
  "x..x..x...x..x..",  // Bossa nova
  "x..x..x.x..x..x.",  // Double tresillo
  "x..x.x.x..x.x.x.",  // Euclidean 7
  "x.xx.x.x.xx.x.x.",  // Euclidean 9
  "x.xx.xx.xx.xx.xx",  // Euclidean 11
  "x.xxxx.xxxx.xxxx",  // Euclidean 13
  "xxxxxxxxxxxxxxxx",  // Ends in a 1/32 roll
  "xxxxxxxxxxxxxxxx",  // Twice as fast: 1/32, ends in a 1/64 roll
};

enum RandomPurpose {
  RANDOM_MUTATION,
  RANDOM_SLICE,
  RANDOM_SHUFFLE,
  RANDOM_DROP,
  RANDOM_STUCK
};

// The proportion of steps which play another slice after a mutation.
const float kMutationAmount = 0.25f;

// It gets stuck on the last beat of every 4 bars, for this number of steps, until
// the end of a bar. The last setting is immediate, and has no end.
const int kNumStuckSettings = 4;
const int kStuckLengths[] = { 4, 20, 36 };
const int kStepsPerPhrase = 4 * kStepsPerBar;
const int kStuckForever = 1 << 30;

// How many times the beat is played from its beginning in each step. The last
// one goes on during the dots. There is a variation at the end of each bar.
const int kNumStuckPatterns = 4;
const char* const kStuckBeats[] = { "1...", "1.1.", "1...", "1111" };
const char* const kStuckEnds[] = { "1124", "1.24", "2224", "1244" };
const float kReversedEnds = 0.25f;

// The longest sweep of the filter, in steps.
const int kMaxSweep = 16;

// The part of a bipolar parameter beyond its dead zone, from 0 to 1.
inline float Amount(float x) {
  return min(max((fabsf(x) - kDeadZone) / (1.0f - kDeadZone), 0.0f), 1.0f);
}

// The value of a knob from 0 to 1, once modulated. new_random is false to leave
// out what changes on each hit.
inline float Modulate(
    float base,
    const SliceModulation& m,
    const SliceLfo& lfo,
    bool new_random) {
  if (m.attenuverter == 0.0f) {
    return base;
  } else if (!m.has_cv) {
    if (m.attenuverter < 0.0f) {
      base -= m.attenuverter * lfo.value();
    } else if (new_random) {
      base += m.attenuverter * (Random::GetFloat() - base);
    }
  } else if (m.attenuverter > 0.0f) {
    base += m.attenuverter * m.cv;
  } else if (new_random) {
    base -= m.attenuverter * max(m.cv, 0.0f) * PseudoGaussian();
  }
  CONSTRAIN(base, 0.0f, 1.0f);
  return base;
}

inline float ModulateBipolar(
    float base,
    const SliceModulation& m,
    const SliceLfo& lfo,
    bool new_random) {
  return 2.0f * Modulate(0.5f * base + 0.5f, m, lfo, new_random) - 1.0f;
}

// By how many steps to move. The CV goes through the whole loop in 5V. Random
// values go back in time.
inline int ModulateSteps(
    const SliceModulation& m, const SliceLfo& lfo, int loop) {
  float amount = 0.0f;
  if (!m.has_cv) {
    amount = m.attenuverter > 0.0f
        ? -m.attenuverter * Random::GetFloat()
        : 0.5f * m.attenuverter * lfo.value();
  } else if (m.attenuverter > 0.0f) {
    amount = m.attenuverter * m.cv;
  } else {
    amount = 0.5f * m.attenuverter * max(m.cv, 0.0f) * PseudoGaussian();
  }
  const int steps = int(floorf(amount * float(loop) + 0.5f)) % loop;
  return steps < 0 ? steps + loop : steps;
}

inline bool ChangesOnEachHit(const SliceModulation& m) {
  return m.has_cv ? m.attenuverter < 0.0f : m.attenuverter > 0.0f;
}

inline uint32_t Hash(uint32_t a, uint32_t b, uint32_t c) {
  uint32_t h = a * 0x9e3779b1 + b * 0x85ebca77 + c * 0xc2b2ae3d + 0x27d4eb2f;
  h ^= h >> 15;
  h *= 0x2c1b3c6d;
  h ^= h >> 12;
  h *= 0x297a2d39;
  h ^= h >> 15;
  return h;
}

inline float HashToFloat(uint32_t h) {
  return float(h >> 8) / 16777216.0f;
}

void SliceSequencer::Init() {
  rhythm_ = RHYTHM_SILENCE;
  infinite_ = false;
  held_ = false;
  held_reverse_ = false;
  held_type_ = SLICE_EVENT_HIT;
  held_slice_ = 0;
  held_position_ = 0.0f;
  max_repeats_ = 4;
  recorded_ = false;
  recording_paused_ = false;
  stuck_ = false;
  stuck_slice_ = 0;
  stuck_steps_left_ = 0;
  stuck_random_ = 0;
  stuck_pattern_ = kStuckBeats[0];
  stuck_reverse_ = false;
  num_events_ = 0;
  for (int i = 0; i < 4; ++i) {
    lfo_[i].Init();
  }
  Restore();
}

void SliceSequencer::Mutate() {
  for (int i = 0; i < kStepsPerBar; ++i) {
    ++generation_[i];
  }
}

void SliceSequencer::Restore() {
  fill(&generation_[0], &generation_[kStepsPerBar], 0);
}

float SliceSequencer::Random(int step, int purpose) const {
  return HashToFloat(Hash(step, generation_[step], purpose));
}

void SliceSequencer::SelectRhythm(float density) {
  // One unit per rhythm.
  const float x = 2.0f * density - 1.0f;
  float position = float(RHYTHM_SILENCE) + 0.5f;
  if (x < -kDeadZone) {
    position = float(RHYTHM_SILENCE) * (1.0f - Amount(x)) - 0.0001f;
  } else if (x > kDeadZone) {
    position = float(RHYTHM_FIRST_PATTERN) + \
        float(NUM_RHYTHMS - RHYTHM_FIRST_PATTERN) * Amount(x);
  }
  const float hysteresis = 0.1f;
  if (position < float(rhythm_) - hysteresis ||
      position > float(rhythm_ + 1) + hysteresis) {
    rhythm_ = int(position);
    CONSTRAIN(rhythm_, 0, NUM_RHYTHMS - 1);
  }
}

int SliceSequencer::echo_steps() const {
  const uint8_t steps[NUM_RHYTHMS] = {
    1, 1, 3, 3, 3, 4, 4, 4,  // From 1/64 to 2/1.
    3,  // Silence, or the plain loop.
    4, 4, 4, 4, 3, 3, 3, 2, 2, 1, 1  // Patterns.
  };
  return steps[rhythm_];
}

int SliceSequencer::CountHits(int long_step) const {
  const int step = long_step % kStepsPerBar;
  if (rhythm_ == RHYTHM_SILENCE) {
    return 0;
  } else if (rhythm_ == RHYTHM_1_64) {
    return 4;
  } else if (rhythm_ == RHYTHM_1_32) {
    return 2;
  } else if (rhythm_ <= RHYTHM_2_1) {
    return long_step % (1 << (rhythm_ - RHYTHM_1_16)) == 0 ? 1 : 0;
  } else if (rhythm_ >= RHYTHM_LAST_PATTERN - 1) {
    const int hits = rhythm_ == RHYTHM_LAST_PATTERN ? 2 : 1;
    return step >= kStepsPerBar - 2 ? 2 * hits : hits;
  }
  return kPatterns[rhythm_ - RHYTHM_FIRST_PATTERN][step] == 'x' ? 1 : 0;
}

// Whether the hits of this step are missing: first those on odd steps, then
// between beats, then on beats. The first one of the bar always remains.
bool SliceSequencer::Dropped(int step, float amount) const {
  float first = 0.0f;
  float range = 0.35f;
  if (step == 0) {
    return false;
  } else if (step == kStepsPerBar / 2) {
    first = 0.8f;
    range = 0.15f;
  } else if (step % kStepsPerBeat == 0) {
    first = 0.6f;
    range = 0.2f;
  } else if (step % 2 == 0) {
    first = 0.3f;
  }
  return amount > first + range * Random(step, RANDOM_DROP);
}

void SliceSequencer::Rest() {
  num_events_ = 1;
  SliceEvent* e = &event_[0];
  e->type = SLICE_EVENT_REST;
  e->time = 0.0f;
  e->slice = 0;
  e->start = 0.0f;
  e->duration = 0.0f;
  e->shape = -1.0f;
  e->sweep = 0.0f;
  e->infinite = false;
  e->reverse = false;
}

// Called on the beat.
void SliceSequencer::SelectStuckBeat(
    int long_step, int slice, bool reverse, float amount) {
  const bool was_stuck = stuck_;
  stuck_ = false;
  if (!recorded_ || amount >= 0.0f || Amount(amount) == 0.0f) {
    return;
  }
  const int setting = min(
      int(Amount(amount) * float(kNumStuckSettings)), kNumStuckSettings - 1);
  stuck_steps_left_ = kStuckForever;
  if (setting < kNumStuckSettings - 1) {
    stuck_steps_left_ = kStuckLengths[setting] - \
        (long_step + kStepsPerBeat) % kStepsPerPhrase;
    if (stuck_steps_left_ <= 0) {
      return;
    }
  }
  stuck_ = true;
  if (!was_stuck) {
    stuck_slice_ = slice;
    stuck_random_ = Hash(long_step, 0, RANDOM_STUCK);
  }

  const int beat = long_step / kStepsPerBeat;
  const uint32_t h = Hash(beat, generation_[0] + stuck_random_, RANDOM_STUCK);
  const bool end_of_bar = beat % (kStepsPerBar / kStepsPerBeat) == \
      kStepsPerBar / kStepsPerBeat - 1;
  stuck_reverse_ = reverse;
  if (end_of_bar && (was_stuck || stuck_steps_left_ <= kStepsPerBeat)) {
    stuck_pattern_ = kStuckEnds[(h >> 4) % kNumStuckPatterns];
    stuck_reverse_ = reverse != (HashToFloat(h) < kReversedEnds);
  } else if (!was_stuck) {
    stuck_pattern_ = kStuckBeats[0];
  } else {
    const uint32_t g = Hash(0, generation_[0] + stuck_random_, RANDOM_STUCK);
    stuck_pattern_ = kStuckBeats[(g >> 4) % kNumStuckPatterns];
  }
}

void SliceSequencer::RepeatStuckBeat(int step, int loop, float shape) {
  recording_paused_ = stuck_steps_left_ > 1;
  --stuck_steps_left_;
  const int i = step % kStepsPerBeat;
  if (stuck_pattern_[i] == '.') {
    return;
  }
  int repeats = stuck_pattern_[i] - '0';
  while (repeats > max_repeats_) {
    repeats >>= 1;
  }
  int steps = 1;
  while (i + steps < kStepsPerBeat && stuck_pattern_[i + steps] == '.') {
    ++steps;
  }
  for (int j = 0; j < repeats; ++j) {
    SliceEvent* e = &event_[num_events_++];
    e->type = SLICE_EVENT_HIT;
    e->time = float(j) / float(repeats);
    // Reversed pieces start from their last step.
    e->slice = (stuck_slice_ + (stuck_reverse_ ? steps - 1 : 0)) % loop;
    e->start = 0.0f;
    e->duration = float(steps) / float(repeats);
    e->shape = shape;
    e->sweep = e->duration;
    e->infinite = false;
    e->reverse = stuck_reverse_;
  }
}

// A random permutation of the first steps of the pattern.
int SliceSequencer::Shuffle(int step, int size) const {
  uint8_t steps[kStepsPerBar];
  for (int i = 0; i < size; ++i) {
    steps[i] = i;
  }
  for (int i = size - 1; i > 0; --i) {
    const uint32_t h = Hash(i, generation_[0], RANDOM_SHUFFLE);
    swap(steps[i], steps[(h >> 8) % uint32_t(i + 1)]);
  }
  return steps[step];
}

// Which step of the loop to play instead of the given one.
int SliceSequencer::Reorder(int step, int loop, float order) const {
  const float amount = Amount(order);
  if (amount == 0.0f) {
    return step;
  }
  if (order < 0.0f) {
    // Back in time. By beats, or by more when the loop is very long. Loops of
    // less than a bar are divided in 4.
    const int unit = max(min(kStepsPerBeat, loop / 4), max(loop / 16, 1));
    const int positions = loop / unit - 1;
    if (positions < 1) {
      return step;
    }
    const int shift = 1 + min(int(amount * float(positions)), positions - 1);
    return (step + loop - shift * unit) % loop;
  }
  // Each bar is reordered on its own.
  const int size = min(loop, kStepsPerBar);
  const int bar = step - step % size;
  const int i = step % size;
  switch (min(int(amount * float(NUM_ORDERS)), NUM_ORDERS - 1)) {
    case ORDER_REPEAT:
      // The first half of each beat, twice.
      return bar + (size >= kStepsPerBeat ? i & ~2 : i);
    case ORDER_SWAP:
      return bar + (i ^ min(kStepsPerBeat, size / 2));
    case ORDER_BACKWARDS:
      return bar + size - 1 - i;
    case ORDER_DOUBLE_SPEED:
      return bar + 2 * i % size;
    default:
      return bar + Shuffle(i, size);
  }
}

// Plays the loop in time with the clock, without any hit. Returns false when it
// has not started yet.
bool SliceSequencer::Loop(int long_step, int loop, int slice, bool reverse) {
  if (!(held_ && held_type_ == SLICE_EVENT_LOOP) &&
      long_step % kStepsPerBeat) {
    // Start on a beat.
    if (held_) {
      Continue(loop);
    }
    return false;
  }
  held_ = true;
  held_type_ = SLICE_EVENT_LOOP;
  held_reverse_ = reverse;
  held_slice_ = slice;
  held_position_ = 0.0f;
  Continue(loop);
  return true;
}

// Prolongs what was played during the previous step.
void SliceSequencer::Continue(int loop) {
  const int steps = int(held_position_ + 0.001f);
  held_position_ = max(held_position_ - float(steps), 0.0f);
  held_slice_ += held_reverse_ ? loop - steps % loop : steps;
  held_slice_ %= loop;

  SliceEvent* e = &event_[num_events_++];
  e->type = held_type_ == SLICE_EVENT_LOOP
      ? SLICE_EVENT_LOOP : SLICE_EVENT_CONTINUATION;
  e->time = 0.0f;
  e->slice = held_slice_;
  e->start = held_position_;
  e->duration = 1.0f;
  e->shape = -1.0f;
  e->sweep = 0.0f;
  e->infinite = true;
  e->reverse = held_reverse_;
}

void SliceSequencer::StartStep(
    int long_step,
    int loop,
    bool restarted,
    const SliceParameters& p) {
  const int step = long_step % kStepsPerBar;
  num_events_ = 0;

  // The rhythm changes on the beat.
  if (step % kStepsPerBeat == 0 || restarted) {
    SelectRhythm(p.density);
  }

  for (int i = 0; i < 4; ++i) {
    lfo_[i].Step();
  }

  int hits = CountHits(long_step);

  // Without hits, whatever goes on keeps the duration drawn for its hit.
  const bool looping = rhythm_ == RHYTHM_SILENCE;
  float size = p.size;
  if (hits || looping || !ChangesOnEachHit(p.size_modulation)) {
    size = ModulateBipolar(size, p.size_modulation, lfo_[1], hits > 0);
    const float amount = Amount(size);
    infinite_ = amount > (infinite_ ? kInfiniteSize - 0.02f : kInfiniteSize);
  }
  held_ = held_ && infinite_ && !restarted;
  held_position_ += 1.0f;
  const float breaks = ModulateBipolar(
      p.breaks, p.breaks_modulation, lfo_[3], true);

  bool reverse = size < 0.0f;
  int slice = long_step % loop;
  if (looping && reverse) {
    slice = loop - 1 - slice;
  }
  slice = (Reorder(slice, loop, p.order) +
      ModulateSteps(p.order_modulation, lfo_[0], loop)) % loop;

  // Being stuck replaces all hits, but not silence.
  const bool audible = !looping || infinite_;
  recording_paused_ = false;
  if (restarted || !audible) {
    stuck_ = false;
  }
  if (audible && (step % kStepsPerBeat == 0 || restarted)) {
    SelectStuckBeat(long_step, slice, reverse, breaks);
  }
  const float shape = looping ? -1.0f : ModulateBipolar(
      p.shape, p.shape_modulation, lfo_[2], hits > 0 || stuck_);
  if (stuck_) {
    // What was held goes on afterwards.
    RepeatStuckBeat(step, loop, shape);
    return;
  }

  const bool dropped = breaks > 0.0f && Dropped(step, Amount(breaks));
  if (!hits) {
    if (!looping || !infinite_) {
      if (held_) {
        Continue(loop);
      }
    } else if (Loop(long_step, loop, slice, reverse) && dropped) {
      // The loop comes back on the next step.
      Rest();
    }
    return;
  } else if (dropped) {
    held_ = false;
    Rest();
    return;
  }
  if (generation_[step] && Random(step, RANDOM_MUTATION) < kMutationAmount) {
    slice += int(Random(step, RANDOM_SLICE) * float(loop));
    slice %= loop;
  }

  // For how long: from 1/8 of a step around noon, to a bar.
  const float duration = SemitonesToRatio(
      12.0f * (7.0f * min(Amount(size) / kInfiniteSize, 1.0f) - 3.0f));

  // How long until the next hit.
  int gap = 1;
  while (gap < kMaxSweep && !CountHits((long_step + gap) % kMaxLoopSteps)) {
    ++gap;
  }

  const float interval = 1.0f / float(hits);
  for (int i = 0; i < hits; ++i) {
    const float available = interval + (i == hits - 1 ? float(gap - 1) : 0.0f);
    SliceEvent* e = &event_[num_events_++];
    e->type = SLICE_EVENT_HIT;
    e->time = float(i) * interval;
    e->slice = slice;
    // Hits on 1/32 and 1/64 play the slice in order.
    e->start = float(i) * interval;
    e->duration = duration;
    e->shape = shape;
    e->sweep = infinite_ ? available : min(duration, available);
    e->infinite = infinite_;
    e->reverse = reverse;
  }
  Hold();
}

// If the last event is infinite, prolong it during the next steps.
void SliceSequencer::Hold() {
  const SliceEvent& last = event_[num_events_ - 1];
  held_ = last.infinite;
  if (held_) {
    held_type_ = SLICE_EVENT_HIT;
    held_reverse_ = last.reverse;
    held_slice_ = last.slice;
    held_position_ = last.start - last.time;
  }
}

}  // namespace beads
