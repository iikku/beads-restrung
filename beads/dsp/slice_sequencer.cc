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

// The longest time taken by all the bounces of a hit, and the shortest time
// between two of them, in steps.
const float kBounceSpan = 4.0f;
const float kMinBounceInterval = 1.0f / 16.0f;
const int kMaxBounces = 8;

// SHAPE at which ratchets start leaking to the left and right: 4 repeats.
const float kLeakStart = 0.4f;
const float kMaxLeak = 0.75f;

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
  RANDOM_GLITCH,
  RANDOM_GLITCH_TYPE,
  RANDOM_GLITCH_VARIANT
};

// The proportion of steps which play another slice after a mutation.
const float kMutationAmount = 0.25f;

// Glitches: number of repeats, number of on/off cycles, duration in steps,
// number of repeats per step, position of the repeated part in the slice.
const int kStutters[] = { 2, 4, 8 };
const int kChops[] = { 2, 4, 4 };
const float kCuts[] = { 0.0625f, 0.125f, 0.25f };
const int kBuzzes[] = { 16, 24, 32 };
const float kBuzzStart = 0.125f;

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
  num_bounces_ = 0;
  bounce_interval_ = 0.0f;
  bounce_ratio_ = 0.0f;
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

// Three kinds of glitches on each side. Turning the knob first adds those of the
// first kind, one step after the other, then those of the next one. At the end,
// there is one on each hit.
SliceSequencer::Glitch SliceSequencer::SelectGlitch(
    int step, float amount) const {
  const int side = amount < 0.0f ? 0 : 3;
  const int kind = int(Random(step, RANDOM_GLITCH_TYPE + 16 * side) * 3.0f);
  const float threshold = float(kind) + Random(step, RANDOM_GLITCH + 16 * side);
  return 3.0f * Amount(amount) > threshold
      ? Glitch(GLITCH_STUTTER + side + kind) : GLITCH_NONE;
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
  e->gain = 1.0f;
  e->pan = 0.0f;
  e->crush = 0.0f;
  e->infinite = true;
  e->reverse = held_reverse_;
}

// The last event bounces like a ball: the intervals and the gain are multiplied
// by the same ratio each time. All the bounces fit in the given span, which
// starts with the event.
void SliceSequencer::StartBounce(float shape, float span) {
  const float amount = Amount(shape);
  num_bounces_ = 0;
  if (shape > 0.0f || amount == 0.0f) {
    return;
  }
  num_bounces_ = min(1 + int(amount * float(kMaxBounces)), kMaxBounces);
  bounce_ratio_ = 0.5f + 0.3f * amount;
  bounce_interval_ = min(span, kBounceSpan) * (1.0f - bounce_ratio_);
  bounce_ = event_[num_events_ - 1];
  bounce_.time += bounce_interval_;
  bounce_.gain *= bounce_ratio_;
}

// Adds the bounces which happen before the given time.
void SliceSequencer::Bounce(float end) {
  while (num_bounces_ && bounce_.time < end) {
    if (bounce_interval_ < kMinBounceInterval || num_events_ >= MAX_EVENTS) {
      num_bounces_ = 0;
      return;
    }
    event_[num_events_++] = bounce_;
    --num_bounces_;
    bounce_interval_ *= bounce_ratio_;
    bounce_.time += bounce_interval_;
    bounce_.gain *= bounce_ratio_;
  }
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
  bounce_.time -= 1.0f;
  if (restarted) {
    num_bounces_ = 0;
  }
  const Glitch glitch = SelectGlitch(
      step, ModulateBipolar(p.glitch, p.glitch_modulation, lfo_[3], true));
  const int variant = int(Random(step, RANDOM_GLITCH_VARIANT) * 3.0f);

  bool reverse = size < 0.0f;
  int slice = long_step % loop;
  if (looping && reverse) {
    slice = loop - 1 - slice;
  }
  slice = (Reorder(slice, loop, p.order) +
      ModulateSteps(p.order_modulation, lfo_[0], loop)) % loop;
  if (!hits) {
    if (infinite_ && looping) {
      num_bounces_ = 0;
      if (!Loop(long_step, loop, slice, reverse) || glitch == GLITCH_NONE) {
        return;
      }
      // Replace this step of the loop, which comes back on the next one.
      num_events_ = 0;
      hits = 1;
    } else {
      if (held_) {
        Continue(loop);
      }
      const int first_bounce = num_events_;
      Bounce(1.0f);
      if (num_events_ > first_bounce) {
        Hold();
      }
      return;
    }
  } else if (generation_[step] &&
      Random(step, RANDOM_MUTATION) < kMutationAmount) {
    slice += int(Random(step, RANDOM_SLICE) * float(loop));
    slice %= loop;
  }
  const bool in_loop = held_ && held_type_ == SLICE_EVENT_LOOP && looping;

  // For how long: from 1/8 of a step around noon, to a bar.
  float duration = in_loop ? 1.0f : SemitonesToRatio(
      12.0f * (7.0f * min(Amount(size) / kInfiniteSize, 1.0f) - 3.0f));
  bool infinite = infinite_ && !in_loop;

  // Ratchets.
  const int ratchets[] = { 1, 2, 3, 4, 6, 8 };
  int repeats = 1;
  float leak = 0.0f;
  const float shape_value = in_loop ? 0.0f : ModulateBipolar(
      p.shape, p.shape_modulation, lfo_[2], true);
  const float shape = Amount(shape_value);
  if (shape_value > 0.0f && shape > 0.0f) {
    repeats = ratchets[1 + min(int(shape * 5.0f), 4)];
    leak = kMaxLeak * max((shape - kLeakStart) / (1.0f - kLeakStart), 0.0f);
  }

  // Glitches which cut the slice into pieces replace the repeats of SHAPE.
  float start = 0.0f;
  float crush = 0.0f;
  bool in_pieces = true;
  switch (glitch) {
    case GLITCH_STUTTER:
      repeats = kStutters[variant];
      duration = 1.0f / float(hits * repeats);
      break;
    case GLITCH_CHOP:
      repeats = kChops[variant];
      duration = 0.5f / float(hits * repeats);
      infinite = false;
      break;
    case GLITCH_BUZZ:
      hits = 1;
      repeats = kBuzzes[variant];
      start = kBuzzStart;
      duration = 1.0f / float(repeats);
      break;
    default:
      in_pieces = false;
      if (glitch == GLITCH_REVERSE) {
        reverse = !reverse;
      } else if (glitch == GLITCH_CUT) {
        duration = min(duration, kCuts[variant]);
        infinite = false;
      } else if (glitch == GLITCH_CRUSH) {
        crush = float(variant + 1) / 3.0f;
      }
      break;
  }
  if (in_pieces) {
    leak = 0.0f;
  }

  // How long until the next hit.
  int gap = 1;
  while (gap < int(kBounceSpan) &&
      !CountHits((long_step + gap) % kMaxLoopSteps)) {
    ++gap;
  }

  num_bounces_ = 0;
  const float interval = 1.0f / float(hits * repeats);
  for (int i = 0; i < hits; ++i) {
    for (int j = 0; j < repeats && num_events_ < MAX_EVENTS; ++j) {
      SliceEvent* e = &event_[num_events_++];
      e->type = SLICE_EVENT_HIT;
      e->time = float(i * repeats + j) * interval;
      e->slice = slice;
      // Hits on 1/32 and 1/64 play the slice in order, and so do the pieces of
      // a chopped slice. Repeats start from the same place.
      e->start = start + float(i) / float(hits);
      if (glitch == GLITCH_CHOP) {
        e->start += float(j) * interval;
      }
      e->duration = duration;
      e->gain = 1.0f;
      e->pan = j == 0 ? 0.0f : (j & 1 ? -leak : leak);
      e->crush = crush;
      e->infinite = infinite;
      e->reverse = reverse;
    }
    if (!in_pieces) {
      const bool last = i == hits - 1;
      StartBounce(shape_value, interval + (last ? float(gap - 1) : 0.0f));
      Bounce(last ? 1.0f : float((i + 1) * repeats) * interval);
    }
  }
  if (in_loop) {
    return;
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
