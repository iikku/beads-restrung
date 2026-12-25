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
  RANDOM_DISORDER,
  RANDOM_SLICE,
  RANDOM_TIMING,
  RANDOM_DURATION,
  RANDOM_EVOLUTION
};

// The part of a bipolar parameter beyond its dead zone, from 0 to 1.
inline float Amount(float x) {
  return min(max((fabsf(x) - kDeadZone) / (1.0f - kDeadZone), 0.0f), 1.0f);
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
  bar_ = 0;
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

int SliceSequencer::CountHits(int phrase_step) const {
  const int step = phrase_step % kStepsPerBar;
  if (rhythm_ == RHYTHM_SILENCE) {
    return 0;
  } else if (rhythm_ == RHYTHM_1_64) {
    return 4;
  } else if (rhythm_ == RHYTHM_1_32) {
    return 2;
  } else if (rhythm_ <= RHYTHM_2_1) {
    return phrase_step % (1 << (rhythm_ - RHYTHM_1_16)) == 0 ? 1 : 0;
  } else if (rhythm_ >= RHYTHM_LAST_PATTERN - 1) {
    const int hits = rhythm_ == RHYTHM_LAST_PATTERN ? 2 : 1;
    return step >= kStepsPerBar - 2 ? 2 * hits : hits;
  }
  return kPatterns[rhythm_ - RHYTHM_FIRST_PATTERN][step] == 'x' ? 1 : 0;
}

int SliceSequencer::CountFillHits(
    int step,
    float fill,
    int hits,
    int* first_step) const {
  const int remaining = kStepsPerPhrase - step;
  const float amount = Amount(fill);
  *first_step = -1;
  if (amount == 0.0f || rhythm_ == RHYTHM_SILENCE) {
    return hits;
  }
  if (fill < 0.0f) {
    // Drop the end of the phrase: from one step to a whole bar.
    return remaining <= 1 + int(amount * 15.99f) ? 0 : hits;
  }
  const int length[] = { 2, 4, 4, 8 };
  const int speed[] = { 2, 2, 4, 4 };
  const int level = min(int(amount * 4.0f), 3);
  if (remaining > length[level]) {
    return hits;
  }
  *first_step = kStepsPerPhrase - length[level];
  // The longest roll speeds up half way through.
  // A roll is never slower than the rhythm it replaces.
  return max(hits, level == 3 && remaining > 4 ? 2 : speed[level]);
}

// Plays the loop in time with the clock, without any hit.
void SliceSequencer::Loop(int phrase_step, int loop, int offset, bool reverse) {
  if (!(held_ && held_type_ == SLICE_EVENT_LOOP) &&
      phrase_step % kStepsPerBeat) {
    // Start on a beat.
    if (held_) {
      Continue(loop);
    }
    return;
  }
  const int step = phrase_step % loop;
  held_ = true;
  held_type_ = SLICE_EVENT_LOOP;
  held_reverse_ = reverse;
  held_slice_ = ((reverse ? loop - 1 - step : step) + offset) % loop;
  held_position_ = 0.0f;
  Continue(loop);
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
    int phrase_step,
    int loop,
    bool restarted,
    const SliceParameters& p) {
  const int step = phrase_step % kStepsPerBar;
  num_events_ = 0;

  // The rhythm changes on the beat.
  if (step % kStepsPerBeat == 0 || restarted) {
    SelectRhythm(p.density);
  }

  // Each step may mutate once per bar, up to half of the time.
  if (step == 0) {
    ++bar_;
  }
  const float evolution = Amount(p.evolution);
  if (p.evolution < 0.0f && evolution > 0.0f && phrase_step < kStepsPerBar) {
    generation_[step] = 0;
  } else if (HashToFloat(Hash(step, bar_, RANDOM_EVOLUTION)) <
      0.5f * evolution) {
    ++generation_[step];
  }

  const float size = Amount(p.size);
  infinite_ = size > (infinite_ ? kInfiniteSize - 0.02f : kInfiniteSize);
  held_ = held_ && infinite_ && !restarted;
  held_position_ += 1.0f;
  bounce_.time -= 1.0f;
  if (restarted) {
    num_bounces_ = 0;
  }
  const int offset = min(int(p.offset * float(loop)), loop - 1);

  int roll_step;
  const int hits = CountFillHits(
      phrase_step, p.fill, CountHits(phrase_step), &roll_step);
  if (!hits) {
    if (infinite_ && rhythm_ == RHYTHM_SILENCE) {
      num_bounces_ = 0;
      Loop(phrase_step, loop, offset, p.size < 0.0f);
      return;
    } else if (held_) {
      Continue(loop);
    }
    const int first_bounce = num_events_;
    Bounce(1.0f);
    if (num_events_ > first_bounce) {
      Hold();
    }
    return;
  }

  // What to play. Mutations are heard even when DISORDER is off.
  float disorder = Amount(p.disorder);
  if (generation_[step]) {
    disorder = max(disorder, max(0.25f, 0.5f * evolution));
  }
  const int origin = roll_step >= 0 ? roll_step : phrase_step;
  int slice = origin + offset;
  if (roll_step < 0 && Random(step, RANDOM_DISORDER) < disorder) {
    const float r = Random(step, RANDOM_SLICE);
    if (p.disorder < -kDeadZone) {
      const int distance[] = { -2, -1, 1, 2 };
      slice += loop + distance[int(r * 4.0f)];
    } else {
      slice += int(r * float(loop));
    }
  }
  slice %= loop;

  // For how long: from 1/8 of a step around noon, to a bar.
  float duration = SemitonesToRatio(
      12.0f * (7.0f * min(size / kInfiniteSize, 1.0f) - 3.0f));
  const float deviation = Amount(p.deviation);
  if (p.deviation > 0.0f && deviation > 0.0f) {
    duration *= SemitonesToRatio(
        24.0f * deviation * (2.0f * Random(step, RANDOM_DURATION) - 1.0f));
  }

  // When. Nothing can be early on a clock pulse, so everything is late.
  float delay = step & 1 ? 0.5f * Amount(p.swing) : 0.0f;
  if (p.deviation < 0.0f) {
    delay += (1.0f - delay) * 0.5f * deviation * Random(step, RANDOM_TIMING);
  }

  // What was playing goes on until a late hit.
  if (held_ && delay > 0.0f) {
    Continue(loop);
  }

  Bounce(delay);
  num_bounces_ = 0;

  // Ratchets.
  const int ratchets[] = { 1, 2, 3, 4, 6, 8 };
  int repeats = 1;
  float leak = 0.0f;
  const float shape = Amount(p.shape);
  if (p.shape > 0.0f && shape > 0.0f && roll_step < 0) {
    repeats = ratchets[1 + min(int(shape * 5.0f), 4)];
    leak = kMaxLeak * max((shape - kLeakStart) / (1.0f - kLeakStart), 0.0f);
  }

  // How long until the next hit.
  int gap = 1;
  for (; gap < int(kBounceSpan); ++gap) {
    const int next_step = (phrase_step + gap) % kStepsPerPhrase;
    int unused;
    if (CountFillHits(next_step, p.fill, CountHits(next_step), &unused)) {
      break;
    }
  }

  const float interval = (1.0f - delay) / float(hits * repeats);
  for (int i = 0; i < hits; ++i) {
    for (int j = 0; j < repeats && num_events_ < MAX_EVENTS; ++j) {
      SliceEvent* e = &event_[num_events_++];
      e->type = SLICE_EVENT_HIT;
      e->time = delay + float(i * repeats + j) * interval;
      e->slice = slice;
      // Hits on 1/32 and 1/64 play the slice in order. Rolls and ratchets
      // repeat it.
      e->start = roll_step >= 0 ? 0.0f : float(i) / float(hits);
      e->duration = duration;
      e->gain = 1.0f;
      e->pan = j == 0 ? 0.0f : (j & 1 ? -leak : leak);
      e->infinite = infinite_;
      e->reverse = p.size < 0.0f;
    }
    if (roll_step < 0) {
      const bool last = i == hits - 1;
      StartBounce(p.shape, interval + (last ? float(gap - 1) : 0.0f));
      Bounce(last ? 1.0f : delay + float((i + 1) * repeats) * interval);
    }
  }
  Hold();
}

// If the last event is infinite, prolong it during the next steps.
void SliceSequencer::Hold() {
  if (infinite_) {
    const SliceEvent& last = event_[num_events_ - 1];
    held_ = true;
    held_type_ = SLICE_EVENT_HIT;
    held_reverse_ = last.reverse;
    held_slice_ = last.slice;
    held_position_ = last.start - last.time;
  }
}

}  // namespace beads
