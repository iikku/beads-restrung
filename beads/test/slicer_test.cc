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
// Clocked slicer: clock, sequencer, and audio through the whole processor.

#include "beads/test/test_fpu.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "beads/test/test_checker.h"

#define private public
#include "beads/dsp/processor.h"
#undef private

using namespace beads;
using namespace std;
using namespace stmlib;

static uint8_t buffer_1[512 * 1024];
static uint8_t buffer_2[256 * 1024];
static uint16_t reverb_buffer[32768];
static Processor processor;

// The position of SIZE, from its distance to its origin: -1 to 1.
float Size(float x) {
  return kSizeOrigin + x * (x < 0.0f ? kSizeOrigin : 1.0f - kSizeOrigin);
}

SliceParameters Neutral() {
  SliceParameters p;
  memset(&p, 0, sizeof(p));
  p.density = 0.148f;  // 1/16
  p.size = Size(0.76f);  // Each slice lasts until the next one.
  p.shape = -1.0f;
  p.loop = 16;
  return p;
}

// A processor with its clock.
struct Rig {
  SliceParameters p;
  bool patched;
  bool clock_on;
  double period;  // In samples.
  double next_pulse;
  bool frozen;
  SeedButtonState button;
  float feedback;
  long t;
  long last_pulse;
  GateFlags previous;
  vector<float> in;
  vector<float> out;
  vector<float> right;
  vector<long> pulses;
  float (*source)(long t, const Rig& r);

  Rig(int media, bool mono, double bpm)
      : p(Neutral()), patched(true), clock_on(true), next_pulse(0.0),
        frozen(false), button(SEED_BUTTON_STATE_LOCKED), feedback(0.0f), t(0),
        last_pulse(-1), previous(GATE_FLAG_LOW), source(NULL) {
    uint8_t* buffers[] = { buffer_1, buffer_1 + 256 * 1024, buffer_2 };
    processor.Init(buffers, reverb_buffer);
    processor.Configure(Processor::Media(media), mono);
    set_bpm(bpm);
  }

  double rate() const { return processor.sample_rate(); }
  void set_bpm(double bpm) { period = rate() * 60.0 / bpm / 4.0; }

  void Run(double seconds) {
    const int size = int(rate()) / 4000;
    const int seed_delay = size * 10;  // As event_delay in beads.cc.
    for (long end = t + long(seconds * rate()); t < end; ) {
      FloatFrame in_block[24];
      FloatFrame out_block[24];
      GateFlags seed[24];
      bool freeze[24];
      for (int i = 0; i < size; ++i) {
        const long now = t + i;
        if (now >= next_pulse) {
          if (clock_on) {
            pulses.push_back(now);
            last_pulse = now;
          }
          next_pulse += period;
        }
        // The attack of the source is on the pulse; the gate comes later.
        const long since = now - last_pulse;
        previous = seed[i] = ExtractGateFlags(previous,
            last_pulse >= 0 && since >= seed_delay &&
            since < seed_delay + size * 8);
        const float s = source ? source(now, *this) : 0.0f;
        in.push_back(s);
        in_block[i].l = in_block[i].r = s;
        freeze[i] = frozen;
      }
      Processor::MixParameters m;
      m.feedback = feedback;
      m.dry_wet = 1.0f;
      m.reverb_amount = 0.0f;
      m.output_gate = false;
      processor.Process(button, patched ? seed : NULL, freeze, p, m, in_block,
          out_block, size);
      for (int i = 0; i < size; ++i) {
        out.push_back(out_block[i].l);
        right.push_back(out_block[i].r);
      }
      t += size;
    }
  }

  float Peak(long from, long to) const {
    float peak = 0.0f;
    for (long i = from; i < to; ++i) {
      peak = max(peak, fabsf(out[i]));
    }
    return peak;
  }

  float Step(long from) const {
    float step = 0.0f;
    for (size_t i = from + 1; i < out.size(); ++i) {
      if (!std::isfinite(out[i]) || !std::isfinite(right[i])) {
        return 1000.0f;
      }
      step = max(step, fabsf(out[i] - out[i - 1]));
      step = max(step, fabsf(right[i] - right[i - 1]));
    }
    return step;
  }
};

const float kWet = 0.75f;

float Sine(long t, const Rig& r) {
  return 0.4f * sinf(float(fmod(double(t) * 110.0 / r.rate(), 1.0) * 2 * M_PI));
}

float Mixed(long t, const Rig& r) {
  const double x = double(t) / r.rate();
  return float(0.2 * sin(x * 700.0) + 0.15 * sin(x * 5111.0 + x * x * 40.0));
}

// A decaying hit on each pulse, of a level that depends on the step.
float Hits(long t, const Rig& r) {
  if (r.last_pulse < 0) {
    return 0.0f;
  }
  const float x = float(t - r.last_pulse) / float(r.rate());
  const float level = 0.1f + 0.04f * float((r.pulses.size() - 1) % 16);
  return level * expf(-x * 60.0f) * cosf(x * 9000.0f);
}

// Slices played in order are the input, one bar later, plus the pre-roll of the
// slices.
void TestTransparency() {
  test_checker.Start("TestTransparency");
  Rig r(Processor::MEDIA_DIGITAL, false, 150.0);  // 4800 samples per step.
  r.source = &Mixed;
  r.Run(6.0);
  const long bar = 4800 * 16;
  float error = 0.0f;
  for (long i = 2 * bar + 1000; i < long(r.out.size()); ++i) {
    error = max(error, fabsf(r.out[i] - kWet * r.in[i - bar - 215]));
  }
  printf("Error of slices played in order: %f\n", error);
  CHECK(error < 0.001f);

  // Also when the tempo is not a whole number of samples.
  Rig q(Processor::MEDIA_DIGITAL, false, 170.0);
  q.source = &Sine;
  q.Run(8.0);
  CHECK(q.Peak(96000, q.out.size()) < 0.4f * kWet * 1.02f);
  CHECK(q.Step(96000) < 0.4f * kWet * 0.0144f * 2.0f);
}

// All attacks are played, at a constant latency from the clock.
void TestTiming() {
  test_checker.Start("TestTiming");
  for (int media = 0; media < 4; ++media) {
    Random::Seed(getenv("SEED") ? atoi(getenv("SEED")) : 0x21);
    Rig r(media, false, 137.0);
    r.source = &Hits;
    r.p.size = Size(0.3f);
    r.Run(6.0);
    long lowest = 1 << 30;
    long highest = 0;
    float weakest = 10.0f;
    for (size_t i = 33; i + 1 < r.pulses.size(); ++i) {
      const long start = r.pulses[i];
      long loudest = start;
      for (long j = start; j < start + long(r.rate() * 0.02); ++j) {
        if (fabsf(r.out[j]) > fabsf(r.out[loudest])) {
          loudest = j;
        }
      }
      lowest = min(lowest, loudest - start);
      highest = max(highest, loudest - start);
      const float level = kWet * (0.1f + 0.04f * float(i % 16));
      weakest = min(weakest, fabsf(r.out[loudest]) / level);
    }
    printf("Quality %d: latency %.2f to %.2f ms, weakest attack %.2f\n", media,
        lowest * 1000.0 / r.rate(), highest * 1000.0 / r.rate(), weakest);
    // Wow and flutter move the attacks of the lowest quality, by up to 172
    // samples at 24kHz.
    const bool tape = media == Processor::MEDIA_DIRTY_TAPE;
    CHECK(highest * 1000.0 / r.rate() < (tape ? 4.5 + 7.2 : 6.0));
    CHECK(tape || highest - lowest <= 2);
    CHECK(weakest > (media == Processor::MEDIA_DIGITAL ? 0.95f : 0.4f));
  }
}

// Which source hit is heard after pulse i, from its level.
int Heard(const Rig& r, size_t i) {
  const long start = r.pulses[i];
  const float peak = r.Peak(start, start + long(r.rate() * 0.02)) / kWet;
  return peak < 0.05f ? -1 : int((peak - 0.1f) / 0.04f + 0.5f);
}

void TestOffsetFreezeAndDivisions() {
  test_checker.Start("TestOffsetFreezeAndDivisions");
  Rig r(Processor::MEDIA_DIGITAL, false, 140.0);
  r.source = &Hits;
  r.p.size = Size(0.3f);
  r.p.order = -0.1f;  // Three beats back, or one ahead.
  r.Run(5.0);
  bool ok = true;
  for (size_t i = 34; i + 1 < r.pulses.size(); ++i) {
    ok = ok && Heard(r, i) == int((i + 4) % 16);
  }
  CHECK(ok);

  // The loop is still there after a long time, whenever it was frozen.
  r.p.order = 0.0f;
  r.frozen = true;
  r.Run(20.03);
  ok = true;
  for (size_t i = r.pulses.size() - 40; i + 1 < r.pulses.size(); ++i) {
    ok = ok && Heard(r, i) == int(i % 16);
  }
  CHECK(ok);

  // Quarter notes.
  r.p.density = 0.27f;
  r.Run(2.0);
  size_t first = r.pulses.size();
  r.Run(3.0);
  ok = true;
  for (size_t i = first + 1; i + 1 < r.pulses.size(); ++i) {
    ok = ok && Heard(r, i) == (i % 4 == 0 ? int(i % 16) : -1);
  }
  CHECK(ok);

  // Noon.
  r.p.density = 0.5f;
  r.Run(1.0);
  const long silent = r.t;
  r.Run(2.0);
  CHECK(r.Peak(silent, r.t) == 0.0f);
}

void TestStopAndRestart() {
  test_checker.Start("TestStopAndRestart");
  Rig r(Processor::MEDIA_DIGITAL, false, 120.0);
  r.source = &Hits;
  r.p.size = Size(0.3f);
  r.Run(4.6);
  r.frozen = true;
  r.Run(1.0);
  r.clock_on = false;
  r.Run(3.0);
  CHECK(!processor.slicer_.clock().running());
  CHECK(r.Peak(r.t - 48000, r.t) == 0.0f);
  r.clock_on = true;
  r.next_pulse = r.t + 100;
  const size_t first = r.pulses.size();
  r.Run(2.5);
  bool ok = true;
  for (size_t i = first; i + 1 < r.pulses.size(); ++i) {
    ok = ok && Heard(r, i) == int((i - first) % 16);
  }
  CHECK(ok);
  // A short interruption doesn't lose the place.
  const int step = processor.slicer_.clock().step();
  r.clock_on = false;
  r.Run(0.6);
  r.clock_on = true;
  r.next_pulse = r.t + 100;
  r.Run(0.1);
  CHECK(processor.slicer_.clock().step() == step + 1);
}

// SIZE at either end: what is played goes on until the next hit.
void TestInfinite() {
  test_checker.Start("TestInfinite");
  {
    // Without hits: the input, one bar later.
    Rig r(Processor::MEDIA_DIGITAL, false, 150.0);
    r.source = &Mixed;
    r.p.density = 0.5f;
    r.p.size = Size(1.0f);
    r.p.shape = 1.0f;  // No hits, no filter.
    r.Run(6.0);
    const long bar = 4800 * 16;
    float error = 0.0f;
    for (long i = 2 * bar + 1000; i < long(r.out.size()); ++i) {
      error = max(error, fabsf(r.out[i] - kWet * r.in[i - bar - 215]));
    }
    CHECK(error < 0.001f);
    // Back to silence.
    r.p.size = Size(0.8f);
    r.Run(0.3);
    const long silent = r.t;
    r.Run(1.0);
    CHECK(r.Peak(silent, r.t) == 0.0f);
  }
  // A frozen loop follows the clock, slower or faster.
  const double bpm[] = { 140.0, 100.0, 137.3, 170.0 };
  for (int i = 0; i < 4; ++i) {
    Rig r(Processor::MEDIA_DIGITAL, false, 140.0);
    r.source = &Hits;
    r.p.density = 0.5f;
    r.p.size = Size(1.0f);
    r.Run(5.0);
    r.frozen = true;
    r.Run(2.0);
    r.set_bpm(bpm[i]);
    r.Run(1.0);
    const size_t first = r.pulses.size();
    r.Run(8.0);
    bool ok = true;
    float early = 0.0f;
    for (size_t j = first; j + 1 < r.pulses.size(); ++j) {
      ok = ok && Heard(r, j) == int(j % 16);
      early = max(early, r.Peak(r.pulses[j] - 700, r.pulses[j]));
    }
    CHECK(ok);
    // No attack is heard before its time, then again.
    CHECK(early < 0.03f);
  }
  {
    // One hit every two bars: the loop is played in full.
    Rig r(Processor::MEDIA_DIGITAL, false, 140.0);
    r.source = &Hits;
    r.p.density = 0.475f * 7.5f / 8.0f;
    r.p.size = Size(0.76f);
    r.Run(18.0);
    bool ok = true;
    for (size_t i = 34; i + 1 < r.pulses.size(); ++i) {
      ok = ok && Heard(r, i) == int(i % 16);
    }
    CHECK(ok);
  }
  // Without gaps, also in reverse.
  for (int i = 0; i < 8; ++i) {
    Rig r(Processor::MEDIA_DIGITAL, false, i & 1 ? 90.0 : 170.0);
    r.source = &Sine;
    // With hits, as long as possible without a tail.
    r.p.size = Size((i & 2 ? -1.0f : 1.0f) * (i & 4 ? 0.76f : 1.0f));
    r.p.density = i & 4 ? 0.475f * 7.5f / 8.0f : 0.5f;
    r.Run(8.0);
    for (int frozen = 0; frozen < 2; ++frozen) {
      r.frozen = frozen;
      r.Run(1.0);
      const long start = r.t;
      r.Run(12.0);
      float lowest = 1.0f;
      for (long j = start; j + 960 < r.t; j += 240) {
        lowest = min(lowest, r.Peak(j, j + 960));
      }
      printf("Infinite %d, frozen %d: lowest peak in 20ms %.3f\n", i, frozen,
          lowest);
      CHECK(lowest > 0.2f);
    }
  }
}

// White noise, the same at each run.
float Noise(long t, const Rig&) {
  uint32_t h = uint32_t(t) * 0x9e3779b1;
  h ^= h >> 15;
  h *= 0x2c1b3c6d;
  h ^= h >> 12;
  h *= 0x297a2d39;
  h ^= h >> 15;
  return 0.3f * (float(h >> 8) / 8388608.0f - 1.0f);
}

double Correlation(const Rig& a, const Rig& b, long from, double* level) {
  double aa = 0.0;
  double bb = 0.0;
  double ab = 0.0;
  for (long i = from; i < a.t; ++i) {
    aa += a.out[i] * a.out[i];
    bb += b.out[i] * b.out[i];
    ab += a.out[i] * b.out[i];
  }
  *level = 10.0 * log10(bb / aa);
  return ab / sqrt(aa * bb);
}

// SIZE is relative to the time until the next hit, then adds a tail.
void TestSize() {
  test_checker.Start("TestSize");
  SliceSequencer s;
  s.Init();
  SliceParameters p = Neutral();
  for (int rhythm = 0; rhythm < 19; ++rhythm) {
    p.density = rhythm < 8
        ? 0.475f * (float(rhythm) + 0.5f) / 8.0f
        : 0.525f + 0.475f * (float(rhythm - 8) + 0.5f) / 11.0f;
    // When each hit comes, and the next one.
    vector<float> hits;
    for (int i = 0; i < 128; ++i) {
      s.StartStep(i % 64, 64, false, p);
      for (int j = 0; j < s.num_events(); ++j) {
        if (s.event(j).type == SLICE_EVENT_HIT) {
          hits.push_back(float(i) + s.event(j).time);
        }
      }
    }
    vector<float> previous(hits.size(), 0.0f);
    for (int i = 0; i <= 100; ++i) {
      p.size = Size(0.01f * float(i) * (i & 1 ? -1.0f : 1.0f));
      const float amount = 0.01f * float(i);
      size_t hit = 0;
      for (int step = 0; step < 64; ++step) {
        s.StartStep(step, 64, false, p);
        for (int j = 0; j < s.num_events(); ++j) {
          const SliceEvent& e = s.event(j);
          if (e.type != SLICE_EVENT_HIT) continue;
          const float available = hits[hit + 1] - hits[hit];
          CHECK(e.duration >= 0.1249f && e.duration <= available + 0.001f);
          // Never shorter when turned up.
          const float length = e.duration + e.tail;
          CHECK(length >= previous[hit] - 0.001f);
          previous[hit] = length;
          if (amount <= 0.05f) CHECK(fabsf(e.duration - 0.125f) < 0.001f);
          if (amount < 0.7f && available > 0.2f) {
            CHECK(e.duration < 0.99f * available);
          }
          if (amount > 0.72f) CHECK(fabsf(e.duration - available) < 0.001f);
          if (amount < 0.8f) CHECK(e.tail == 0.0f);
          if (amount > 0.83f) CHECK(e.tail > 0.0f);
          if (i == 100) CHECK(fabsf(e.tail - 2.0f * available) < 0.001f);
          CHECK(e.reverse == (p.size < kSizeOrigin));
          ++hit;
        }
      }
    }
  }

  // The tails are heard in all settings, and do not make it louder.
  for (int media = 1; media < 4; ++media) {
    for (int i = 0; i < 12; ++i) {
      const float densities[] = { 0.148f, 0.267f, 0.75f };
      const float orders[] = { 0.0f, -1.0f, 0.5f };
      Rig* r[2];
      double level;
      for (int k = 0; k < 2; ++k) {
        r[k] = new Rig(media, false, 120.0);
        r[k]->source = &Noise;
        r[k]->p.density = densities[i % 3];
        r[k]->p.order = orders[i / 3 % 3];
        r[k]->p.size = Size((k ? 1.0f : 0.76f) * (i & 1 ? -1.0f : 1.0f));
        for (int j = 0; j < 120; ++j) {
          r[k]->Run(0.1);
          int active = 0;
          for (int v = 0; v < 8; ++v) {
            const Slicer::Voice& voice = processor.slicer_.voice_[v];
            active += voice.active && (voice.ringing ||
                voice.gain_increment >= 0.0f);
          }
          CHECK(active <= (k ? 3 : 1));
        }
      }
      const double same = Correlation(
          *r[0], *r[1], long(6 * r[0]->rate()), &level);
      printf("Tails, quality %d, %d: correlation %.2f, level %+.1f dB\n",
          media, i, same, level);
      CHECK(same < 0.9 && same > 0.5);
      CHECK(fabs(level) < 1.5);
      delete r[0];
      delete r[1];
    }
  }
}

int CountEvents(SliceSequencer* s, const SliceParameters& p, int from, int to) {
  int hits = 0;
  for (int i = from; i < to; ++i) {
    s->StartStep(i, 16, false, p);
    for (int j = 0; j < s->num_events(); ++j) {
      const SliceEvent& e = s->event(j);
      CHECK(e.time >= 0.0f && e.time < 1.0f && e.slice >= 0 && e.slice < 16);
      CHECK(!j || e.time > s->event(j - 1).time);
    }
    hits += s->num_events();
  }
  return hits;
}

// Level of a frequency in a part of the output, compared with the source.
double Level(const vector<float>& x, long from, long to, double cycles) {
  double a = 0.0;
  double b = 0.0;
  for (long i = from; i < to; ++i) {
    // Hann window.
    const double w = 0.5 - 0.5 * cos(2 * M_PI * (i - from) / (to - from));
    a += w * x[i] * sin(2 * M_PI * cycles * i);
    b += w * x[i] * cos(2 * M_PI * cycles * i);
  }
  return sqrt(a * a + b * b) * 4.0 / (to - from);
}

float LowAndHigh(long t, const Rig& r) {
  const double x = double(t) / r.rate();
  return float(0.2 * sin(fmod(x * 100.0, 1.0) * 2 * M_PI) +
      0.2 * sin(fmod(x * 4000.0, 1.0) * 2 * M_PI));
}

double Rms(const vector<float>& x, long from, long to) {
  double energy = 0.0;
  for (long i = from; i < to; ++i) {
    energy += x[i] * x[i];
  }
  return sqrt(energy / (to - from));
}

// SHAPE: untouched, the highs go, folds come and go, the lows go.
void TestShape() {
  test_checker.Start("TestShape");
  for (int media = 0; media < 4; ++media) {
    for (int i = 0; i <= 10; ++i) {
      Rig r(media, false, 120.0);
      r.source = &LowAndHigh;
      r.p.density = 0.267f;  // Each beat.
      r.p.size = Size(0.76f);  // As long as that.
      r.p.shape = 0.2f * float(i) - 1.0f;
      r.Run(9.0);
      const long beat = r.pulses[64] + long(r.rate() * 0.0045);
      const long part = long(r.rate() * 0.1);
      double high[5];
      double low[5];
      for (int j = 0; j < 5; ++j) {
        // The wow and flutter spread the energy of the lowest quality: only
        // compare it with itself.
        high[j] = Level(r.out, beat + part * j, beat + part * (j + 1),
            4000.0 / r.rate()) / (0.2 * kWet);
        low[j] = Level(r.out, beat + part * j, beat + part * (j + 1),
            100.0 / r.rate()) / (0.2 * kWet);
      }
      printf("Quality %d, SHAPE %.1f: 4kHz %.3f %.3f %.3f %.3f %.3f, "
          "100Hz %.3f %.3f %.3f %.3f %.3f\n", media, 0.1 * i, high[0], high[1],
          high[2], high[3], high[4], low[0], low[1], low[2], low[3], low[4]);
      CHECK(r.Peak(0, r.t) < 0.5f);
      for (int j = 0; j < 5; ++j) {
        if (i == 0) CHECK(low[j] > 0.95 && (!media || high[j] > 0.98));
        if (i == 3) CHECK(low[j] > 0.55 && (!media || !j || high[j] < high[j - 1]));
        if (i == 10) CHECK(!j || low[j] < low[j - 1]);
        if (i == 10 && media) CHECK(high[j] > 0.5);
      }
      if (i == 3) CHECK(high[4] < 0.05);
      if (i == 10) CHECK(low[0] > 0.8 && low[4] < 0.05);
    }

    // Folds add harmonics, most of all in the middle, at about the same level.
    if (!media) {
      continue;
    }
    for (int i = 0; i < 3; ++i) {
      Rig r(media, false, 120.0);
      r.source = &Sine;
      r.p.density = 0.267f;
      r.p.shape = 0.2f + 0.2f * float(i);
      r.Run(9.0);
      const long beat = r.pulses[64] + long(r.rate() * 0.0045);
      const long part = long(r.rate() * 0.1);
      double harmonic[5];
      for (int j = 0; j < 5; ++j) {
        harmonic[j] = Level(r.out, beat + part * j, beat + part * (j + 1),
            330.0 / r.rate()) / (0.4 * kWet);
      }
      const double level = Rms(r.out, beat, beat + 5 * part) /
          (0.4 * kWet * sqrt(0.5));
      printf("Quality %d, SHAPE %.1f: 3rd harmonic %.3f %.3f %.3f %.3f %.3f, "
          "level %.2f\n", media, 0.6 + 0.1 * i, harmonic[0], harmonic[1],
          harmonic[2], harmonic[3], harmonic[4], level);
      CHECK(harmonic[2] > harmonic[1] && harmonic[1] > harmonic[0]);
      CHECK(harmonic[2] > harmonic[3] && harmonic[3] > harmonic[4]);
      CHECK(level > 0.6 && level < 1.6);
      if (i == 1) CHECK(harmonic[2] > 0.4);
    }
  }
  // Once closed: how steep the high-pass filter is, without any resonance.
  const float rates[] = { 24000.0f, 32000.0f, 48000.0f };
  for (int i = 0; i < 3; ++i) {
    static Slicer slicer;
    slicer.Init(rates[i], 65536);
    const float notes[] = { 200.0f, 500.0f, 750.0f, 1500.0f, 1800.0f, 2200.0f,
        3000.0f, 6000.0f };
    float response[8];
    for (int j = 0; j < 8; ++j) {
      Slicer::Filter filter;
      slicer.StartFilter(&filter, 1.0f, 4000.0f);
      vector<float> x;
      for (int k = 0; k < 40000; ++k) {
        FloatFrame s;
        s.l = s.r = sinf(float(fmod(double(k) * notes[j] / rates[i], 1.0) *
            2 * M_PI));
        Slicer::ProcessFilter(&filter, &s);
        x.push_back(s.l);
      }
      response[j] = 20.0f * log10f(Rms(x, 20000, 40000) * sqrt(2.0) + 1e-9f);
    }
    printf("High-pass at %.0f Hz: 200 Hz %.1f, 500 Hz %.1f, 750 Hz %.1f, "
        "1.5 kHz %.1f, 1.8 kHz %.2f, 2.2 kHz %.2f, 3 kHz %.2f, 6 kHz %.2f dB\n",
        rates[i], response[0], response[1], response[2], response[3],
        response[4], response[5], response[6], response[7]);
    CHECK(response[0] < -60.0f && response[1] < -35.0f && response[2] < -22.0f);
    CHECK(fabsf(response[3] + 3.0f) < 0.3f);
    for (int j = 4; j < 8; ++j) CHECK(response[j] < 0.05f && response[j] > -1.5f);
  }
  // The whole movement fits in the slice, whatever its length.
  for (int i = 0; i < 2; ++i) {
    Rig r(Processor::MEDIA_DIGITAL, false, 120.0);
    r.source = &LowAndHigh;
    r.p.density = 0.267f;
    // One step, then two.
    r.p.size = Size(0.05f + 0.95f * 0.7f * (3.0f + i) / 5.0f);
    r.p.shape = -0.4f;
    r.Run(9.0);
    const long beat = r.pulses[64] + 216;
    const long length = 6000 << i;
    const double first = Level(r.out, beat, beat + length / 4, 1.0 / 12.0);
    const double last = Level(r.out, beat + length * 3 / 4 - 96, beat + length - 96,
        1.0 / 12.0);
    printf("Slice of %ld samples: 4kHz %.3f to %.3f\n", length, first, last);
    CHECK(first > 0.08 && last < 0.01);
    CHECK(r.Peak(beat + length + 300, beat + 24000 - 300) == 0.0f);
  }
  // The filters add no frequency which isn't in the source. The folds only add
  // the odd harmonics of a lone note.
  const float shapes[] = { -0.4f, 0.4f, 1.0f };
  for (int i = 0; i < 3; ++i) {
    Rig r(Processor::MEDIA_DIGITAL, false, 120.0);
    r.source = &Sine;
    r.p.density = 0.267f;
    r.p.size = Size(1.0f);
    r.p.shape = shapes[i];
    r.Run(9.0);
    double worst = 0.0;
    for (int k = 3; k < 80; ++k) {
      if (i == 1 && k % 4 == 2) {
        continue;
      }
      worst = max(worst, Level(r.out, r.pulses[64] + 2000, r.pulses[68] - 2000,
          55.0 * k / 48000.0));
    }
    printf("SHAPE %.1f: other frequencies %.4f\n", 0.5 + 0.5 * shapes[i], worst);
    CHECK(worst < 0.003);
  }
}

// Nothing but smooth transitions, whatever happens. A sine wave has no sudden
// step of its own.
void TestNoClicks() {
  test_checker.Start("TestNoClicks");
  for (int media = 0; media < 4; ++media) {
    for (int mono = 0; mono < 2; ++mono) {
      Rig r(media, mono, 170.0);
      r.source = &Sine;
      Random::Seed(media * 2 + mono + 1);
      r.Run(3.0);
      for (int i = 0; i < 1500; ++i) {
        float* values[] = { &r.p.density, &r.p.order, &r.p.size, &r.p.shape,
            &r.p.breaks };
        for (int j = 0; j < 5; ++j) {
          if (Random::GetFloat() < 0.3f) {
            *values[j] = j < 1 || j == 2
                ? Random::GetFloat() : 2.0f * Random::GetFloat() - 1.0f;
          }
        }
        SliceModulation* modulations[] = { &r.p.order_modulation,
            &r.p.size_modulation, &r.p.shape_modulation,
            &r.p.breaks_modulation };
        for (int j = 0; j < 4; ++j) {
          if (Random::GetFloat() < 0.2f) {
            modulations[j]->attenuverter = 2.0f * Random::GetFloat() - 1.0f;
            modulations[j]->cv = 2.0f * Random::GetFloat() - 1.0f;
            modulations[j]->has_cv = Random::GetFloat() < 0.5f;
          }
        }
        if (Random::GetFloat() < 0.1f) {
          r.p.loop = 4 << int(Random::GetFloat() * 7.0f);
        }
        if (Random::GetFloat() < 0.2f) {
          r.p.density = 0.5f;
        }
        if (Random::GetFloat() < 0.3f) {
          r.p.size = Size(Random::GetFloat() < 0.5f ? 1.0f : -1.0f);
        }
        if (Random::GetFloat() < 0.2f) {
          r.set_bpm(60.0 + 200.0 * Random::GetFloat());
        }
        if (Random::GetFloat() < 0.2f) {
          r.frozen = !r.frozen;
        }
        if (Random::GetFloat() < 0.1f) {
          r.clock_on = !r.clock_on;
        }
        if (Random::GetFloat() < 0.05f) {
          r.patched = !r.patched;
        }
        r.button = Random::GetFloat() < 0.2f
            ? SEED_BUTTON_STATE_ON : SEED_BUTTON_STATE_OFF;
        r.Run(0.1 + 0.3 * Random::GetFloat());
      }
      // At worst: one slice fading in while another one fades out in 2ms.
      const float limit = 0.4f * kWet * float(2.0 / (0.002 * r.rate()) + \
          3.0 * 2.0 * M_PI * 110.0 / r.rate());
      const float step = r.Step(0);
      printf("Quality %d, %s: largest step %.4f, limit %.4f, peak %.2f\n",
          media, mono ? "mono" : "stereo", step, limit, r.Peak(0, r.t));
      // Mu-law and 12-bit steps, and wow and flutter, come on top.
      CHECK(step < limit * (media == Processor::MEDIA_DIGITAL ? 1.0f : 1.5f));
      CHECK(r.Peak(0, r.t) < 0.95f);
    }
  }
}

void TestFeedbackIsBounded() {
  test_checker.Start("TestFeedbackIsBounded");
  for (int media = 0; media < 4; ++media) {
    Rig r(media, false, 170.0);
    r.source = &Mixed;
    r.feedback = 1.0f;
    r.p.density = 1.0f;
    r.p.shape = 1.0f;
    r.p.order_modulation.attenuverter = 1.0f;
    r.p.breaks = 1.0f;
    r.Run(40.0);
    // The limiter lets a few isolated samples through, which the output clips. It
    // must not get worse over time.
    int over = 0;
    for (size_t i = 0; i < r.out.size(); ++i) {
      over += fabsf(r.out[i]) > 1.0f;
    }
    const long half = r.t / 2;
    printf("Full feedback, quality %d: peak %.2f then %.2f, %d samples over, "
        "level %.2f then %.2f\n", media, r.Peak(0, half), r.Peak(half, r.t), over,
        Rms(r.out, half / 2, half), Rms(r.out, half * 3 / 2, r.t));
    CHECK(r.Peak(0, r.t) < 1.15f && over < 50 && r.Step(0) < 2.0f);
    CHECK(Rms(r.out, half * 3 / 2, r.t) < 1.5 * Rms(r.out, half / 2, half));
  }
}

// A recording without slices, as restored at power-up.
void TestFrozenWithoutClock() {
  test_checker.Start("TestFrozenWithoutClock");
  for (int patched = 0; patched < 2; ++patched) {
    Rig r(Processor::MEDIA_DIGITAL, false, 120.0);
    r.source = &Sine;
    r.patched = false;
    r.Run(5.0);
    const int write_ptr = processor.processor_digital_.stereo_delay_line_.write_ptr_;
    processor.slicer_.Init(48000.0f, 192000);
    r.frozen = true;
    r.patched = patched;
    r.Run(3.0);
    CHECK(r.Peak(r.t - 48000, r.t) > 0.25f);
    CHECK(write_ptr ==
        processor.processor_digital_.stereo_delay_line_.write_ptr_);
  }
}

// The loop gets shorter rather than reading overwritten audio.
void TestSlowTempo() {
  test_checker.Start("TestSlowTempo");
  const int bpm[] = { 170, 68, 50, 30, 15 };
  const int loop[] = { 16, 16, 8, 4, 1 };
  for (int i = 0; i < 5; ++i) {
    Rig r(Processor::MEDIA_DIGITAL, false, bpm[i]);
    r.source = &Sine;
    r.Run(24.0);
    printf("%d BPM: loop of %d steps\n", bpm[i], processor.slicer_.loop());
    CHECK(r.Peak(r.t - 48000 * 4, r.t) > 0.29f);
    CHECK(processor.slicer_.loop() == loop[i]);
  }
}

void TestTapTempo() {
  test_checker.Start("TestTapTempo");
  Rig r(Processor::MEDIA_DIGITAL, false, 120.0);
  r.patched = false;
  r.Run(1.0);
  CHECK(fabsf(processor.slicer_.clock().period() - 6000.0f) < 1.0f);
  for (int i = 0; i < 5; ++i) {
    r.button = SEED_BUTTON_STATE_ON;
    r.Run(0.05);
    r.button = SEED_BUTTON_STATE_OFF;
    r.Run(0.35);
  }
  // 0.4s: 150 BPM.
  CHECK(fabsf(processor.slicer_.clock().period() - 4800.0f) < 20.0f);
  // The last tap was on the beat.
  const float position = float(processor.slicer_.clock().step() % 4) + \
      processor.slicer_.clock().elapsed() / 4800.0f;
  CHECK(fabsf(position - 0.4f * 48000.0f / 4800.0f) < 0.02f || position < 0.02f);
}

int Diff(const vector<int>& a, const vector<int>& b) {
  int n = 0;
  for (size_t i = 0; i < a.size(); ++i) {
    n += a[i] != b[i];
  }
  return n;
}

vector<int> Pattern(SliceSequencer* s, const SliceParameters& p, int bars) {
  vector<int> slices;
  for (int i = 0; i < bars * 16; ++i) {
    s->StartStep(i % 64, 16, false, p);
    slices.push_back(s->num_events() ? s->event(0).slice : -1);
  }
  return slices;
}

void TestVariations() {
  test_checker.Start("TestVariations");
  SliceSequencer s;
  s.Init();
  SliceParameters p = Neutral();
  const vector<int> base = Pattern(&s, p, 1);
  CHECK(Pattern(&s, p, 1) == base);
  s.Mutate();
  const vector<int> mutated = Pattern(&s, p, 1);
  CHECK(Diff(base, mutated) >= 1);
  CHECK(Pattern(&s, p, 1) == mutated);
  s.Restore();
  CHECK(Pattern(&s, p, 1) == base);
}

void SetModulation(SliceModulation* m, float attenuverter, float cv, bool has_cv) {
  m->attenuverter = attenuverter;
  m->cv = cv;
  m->has_cv = has_cv;
}

// The four behaviours of an attenurandomizer, on TIME.
void TestAttenurandomizers() {
  test_checker.Start("TestAttenurandomizers");
  SliceSequencer s;
  s.Init();
  SliceParameters p = Neutral();
  p.order = -0.1f;
  const vector<int> base = Pattern(&s, p, 4);
  CHECK(base[0] == 4);

  // A cable: attenuator.
  SetModulation(&p.order_modulation, 0.5f, 0.5f, true);
  vector<int> x = Pattern(&s, p, 4);
  for (int i = 0; i < 64; ++i) {
    CHECK(x[i] == (i + 8) % 16);
  }
  // CVs beyond the end of the loop come back at its beginning.
  SetModulation(&p.order_modulation, 1.0f, -1.5f, true);
  CHECK(Pattern(&s, p, 1)[3] == 15);
  SetModulation(&p.order_modulation, 1.0f, 1.5f, true);
  CHECK(Pattern(&s, p, 1)[3] == 15);
  SetModulation(&p.order_modulation, 1.0f, 1.0f / 16.0f, true);
  CHECK(Pattern(&s, p, 1)[3] == 8);

  // On the other side: no randomness at 0V or below, more as it goes up.
  SetModulation(&p.order_modulation, -1.0f, 0.0f, true);
  CHECK(Pattern(&s, p, 4) == base);
  SetModulation(&p.order_modulation, -1.0f, -1.0f, true);
  CHECK(Pattern(&s, p, 4) == base);
  SetModulation(&p.order_modulation, -1.0f, 1.0f, true);
  x = Pattern(&s, p, 4);
  CHECK(Diff(base, x) > 30 && Pattern(&s, p, 4) != x);

  // No cable: random hits, then an LFO without jumps.
  SetModulation(&p.order_modulation, 1.0f, 0.7f, false);
  x = Pattern(&s, p, 64);
  int count[16] = { 0 };
  for (int i = 0; i < 1024; ++i) {
    ++count[(x[i] + 16 - i % 16) % 16];
  }
  for (int i = 0; i < 16; ++i) {
    CHECK(count[i] > 25 && count[i] < 110);
  }
  p.order = 0.0f;
  SetModulation(&p.order_modulation, -1.0f, 0.7f, false);
  x = Pattern(&s, p, 64);
  int lowest = 16;
  int highest = 0;
  int jump = 0;
  for (int i = 1; i < 1024; ++i) {
    const int a = (x[i - 1] + 16 - (i - 1) % 16) % 16;
    const int b = (x[i] + 16 - i % 16) % 16;
    lowest = min(lowest, b);
    highest = max(highest, b);
    // The first step follows the last one.
    jump = max(jump, min(abs(b - a), 16 - abs(b - a)));
  }
  printf("LFO: from %d to %d, steps of %d\n", lowest, highest, jump);
  CHECK(lowest <= 3 && highest >= 12 && jump <= 4);

  // Random SIZE: an infinite hit stays so until the next one.
  p = Neutral();
  p.density = 0.267f;
  SetModulation(&p.size_modulation, 1.0f, 0.0f, false);
  int infinite = 0;
  for (int i = 0; i < 4096; ++i) {
    s.StartStep(i % 256, 16, false, p);
    if (i % 4 == 0) {
      CHECK(s.event(0).type == SLICE_EVENT_HIT);
      infinite = s.event(0).infinite;
    } else {
      CHECK(s.num_events() == infinite);
    }
  }
}

vector<int> Order(SliceSequencer* s, float order, int loop) {
  SliceParameters p = Neutral();
  p.order = order;
  vector<int> slices;
  for (int i = 0; i < loop; ++i) {
    s->StartStep(i, loop, false, p);
    CHECK(s->num_events() == 1);
    slices.push_back(s->event(0).slice);
    CHECK(slices.back() >= 0 && slices.back() < loop);
  }
  return slices;
}

void TestOrder() {
  test_checker.Start("TestOrder");
  SliceSequencer s;
  s.Init();
  const char* const expected[] = {
    "0 1 0 1 4 5 4 5 8 9 8 9 12 13 12 13 ",
    "4 5 6 7 0 1 2 3 12 13 14 15 8 9 10 11 ",
    "15 14 13 12 11 10 9 8 7 6 5 4 3 2 1 0 ",
    "0 2 4 6 8 10 12 14 0 2 4 6 8 10 12 14 ",
  };
  for (int i = 0; i < 5; ++i) {
    const float order = 0.05f + 0.95f * (float(i) + 0.5f) / 5.0f;
    const vector<int> x = Order(&s, order, 16);
    char text[128] = "";
    for (int j = 0; j < 16; ++j) sprintf(text + strlen(text), "%d ", x[j]);
    printf("Order %d: %s\n", i, text);
    CHECK(i == 4 || !strcmp(text, expected[i]));
    // Four bars: the same thing in each of them.
    const vector<int> y = Order(&s, order, 64);
    for (int j = 0; j < 64; ++j) CHECK(y[j] == x[j % 16] + j / 16 * 16);
  }
  // Each step once, always the same, until SEED is pressed.
  const vector<int> shuffled = Order(&s, 1.0f, 16);
  vector<int> sorted = shuffled;
  sort(sorted.begin(), sorted.end());
  CHECK(sorted == Order(&s, 0.0f, 16) && sorted != shuffled);
  CHECK(Order(&s, 1.0f, 16) == shuffled);
  s.Mutate();
  CHECK(Order(&s, 1.0f, 16) != shuffled);
  s.Restore();
  CHECK(Order(&s, 1.0f, 16) == shuffled);

  // Left: from one loop ago at noon to one unit ago, reaching all positions.
  for (int loop = 1; loop <= 256; loop *= 2) {
    vector<int> shifts;
    for (int i = 0; i <= 1000; ++i) {
      const float order = -float(i) / 1000.0f;
      const vector<int> x = Order(&s, order, loop);
      const int shift = x[0];
      for (int j = 0; j < loop; ++j) CHECK(x[j] == (j + shift) % loop);
      if (shifts.empty() || shifts.back() != shift) shifts.push_back(shift);
    }
    printf("Loop of %d:", loop);
    for (size_t i = 0; i < shifts.size(); ++i) printf(" %d", shifts[i]);
    printf("\n");
    const int unit = loop >= 128 ? loop / 16 : (loop >= 16 ? 4 : max(loop / 4, 1));
    CHECK(int(shifts.size()) == max(loop / unit, 1));
    for (size_t i = 0; i < shifts.size(); ++i) CHECK(shifts[i] == int(i) * unit);
    // All orders are valid for all lengths.
    for (int i = 1; i <= 10; ++i) Order(&s, float(i) / 10.0f, loop);
  }

  // As heard while recording, fully left: what was played one beat ago.
  Rig r(Processor::MEDIA_DIGITAL, false, 140.0);
  r.source = &Hits;
  r.p.size = Size(0.3f);
  r.p.order = -1.0f;
  r.Run(5.0);
  bool ok = true;
  for (size_t i = 34; i + 1 < r.pulses.size(); ++i) {
    ok = ok && Heard(r, i) == int((i - 4) % 16);
  }
  CHECK(ok);
  // The plain loop, in another order.
  r.p.density = 0.5f;
  r.p.size = Size(1.0f);
  r.p.order = 0.5f;
  r.frozen = true;
  r.Run(2.0);
  const size_t first = r.pulses.size();
  r.Run(4.0);
  ok = true;
  for (size_t i = first; i + 1 < r.pulses.size(); ++i) {
    ok = ok && Heard(r, i) == int(15 - i % 16);
  }
  CHECK(ok);
}

const float kStuckForGood = 0.55f;

// PITCH on the right: stuck on a beat, beyond the end of the bar.
void TestStuck() {
  test_checker.Start("TestStuck");
  SliceSequencer s;
  s.Init();
  SliceParameters p = Neutral();
  p.breaks = kStuckForGood;
  // Not before something has been recorded.
  for (int i = 0; i < 16; ++i) {
    s.StartStep(i, 16, false, p);
    CHECK(s.event(0).slice == i && !s.recording_paused());
  }
  s.set_recorded(true);
  const int lengths[] = { 4, 20, 36, 256 };
  for (int setting = 0; setting < 4; ++setting) {
    s.Init();
    s.set_recorded(true);
    p.breaks = 0.05f + 0.57f * (float(setting) + 0.5f) / 4.0f;
    vector<float> all[4];
    for (int pass = 0; pass < 4; ++pass) {
      if (pass == 3) s.Mutate();
      float end = -1.0f;
      for (int i = 0; i < 256; ++i) {
        s.StartStep(i, 16, false, p);
        const int position = setting == 3 ? i : (i + 4) % 64;
        // Turning the knob during these steps gets stuck at once.
        if (!pass) {
          continue;
        }
        if (position >= lengths[setting]) {
          CHECK(!s.recording_paused() && s.num_events() == 1);
          CHECK(pass == 3 || s.event(0).slice == i % 16);
          end = -1.0f;
          continue;
        }
        // The recording starts again one step before the end.
        CHECK(s.recording_paused() ==
            (setting == 3 || position < lengths[setting] - 1));
        CHECK(position || s.num_events());
        for (int j = 0; j < s.num_events(); ++j) {
          const SliceEvent& e = s.event(j);
          const int source = setting == 3 ? 0 : 12;
          const int steps = max(int(e.duration), 1);
          CHECK(e.slice == source + (e.reverse ? steps - 1 : 0) || pass == 3);
          // Without gaps nor overlaps.
          CHECK(end < 0.0f || fabsf(float(i) + e.time - end) < 1e-5f);
          end = float(i) + e.time + e.duration;
          all[pass].push_back(float(i) + e.time);
          all[pass].push_back(e.reverse);
        }
        if (position == lengths[setting] - 1) {
          CHECK(fabsf(end - float(i + 1)) < 1e-5f);
        }
      }
    }
    CHECK(all[1] == all[2] && all[2] != all[3]);
    printf("Stuck %d: %d pieces in 16 bars\n", setting, int(all[1].size() / 2));
  }
  // Back to noon: until the next beat.
  p.breaks = 0.0f;
  s.StartStep(0, 16, false, p);
  CHECK(!s.recording_paused() && s.event(0).slice == 0);
  // Never fast enough to sound like a note.
  p.breaks = kStuckForGood;
  for (double bpm = 40.0; bpm < 260.0; bpm += 7.0) {
    const float step = 15.0f / bpm;
    s.set_step_duration(step);
    int most = 0;
    for (int j = 0; j < 256; ++j) {
      s.StartStep(j, 16, false, p);
      most = max(most, s.num_events());
    }
    CHECK(float(most) / step <= 35.01f && most >= 2);
  }
  // Silence stays silent.
  p.density = 0.5f;
  CHECK(CountEvents(&s, p, 0, 64) == 0 && !s.recording_paused());

  // As heard, at all qualities, with as long a loop as possible: the same beat
  // for as long as the knob stays there, then back in time without any hole.
  for (int media = 0; media < 4; ++media) {
    for (int i = 0; i < 3; ++i) {
      Rig r(media, false, 120.0);
      r.source = &Hits;
      r.p.loop = 256;
      r.p.density = i == 1 ? 0.5f : 0.148f;
      r.p.size = Size(i == 1 ? 1.0f : 0.76f);
      r.Run(32.0 + 0.125 * 4 - 0.02);
      r.p.breaks = kStuckForGood;
      r.Run(20.0);
      int stuck = 0;
      int other = 0;
      for (size_t j = 262; j + 1 < r.pulses.size(); ++j) {
        const int heard = Heard(r, j);
        // Attacks of reversed pieces come late.
        ++(heard == -1 || (heard >= 4 && heard < 8) ? stuck : other);
      }
      const size_t back = r.pulses.size() / 4 * 4 + 4;
      r.p.breaks = 0.0f;
      r.Run(20.0);
      int right = 0;
      int replaced = 0;
      int silent = 0;
      for (size_t j = back + 1; j + 1 < r.pulses.size(); ++j) {
        const int heard = Heard(r, j);
        // Dirty tape changes the levels a bit.
        const bool same = heard == int(j % 16) ||
            (!media && heard + 1 == int(j % 16));
        ++(heard < 0 ? silent : (same ? right : replaced));
      }
      printf("Quality %d, %d: stuck %d, other %d; back %d, replaced %d, "
          "silent %d\n", media, i, stuck, other, right, replaced, silent);
      CHECK(stuck > 100 && other == 0);
      CHECK(silent == 0 && right > 100 && replaced <= 5);
      CHECK(r.Step(0) < 2.0f);
    }
  }
}

// The hit played on each pulse tells which step was recorded.
float LongHits(long t, const Rig& r) {
  if (r.last_pulse < 0) {
    return 0.0f;
  }
  const float x = float(t - r.last_pulse) / float(r.rate());
  const float level = 0.1f + 0.005f * float((r.pulses.size() - 1) % 128);
  return level * expf(-x * 60.0f) * cosf(x * 9000.0f);
}

int HeardLong(const Rig& r, size_t i) {
  return int((r.Peak(r.pulses[i], r.pulses[i] + 1500) / kWet - 0.1f) /
      0.005f + 0.5f);
}

// Stutters replace the hits, without gaps, and come back in each bar.
void TestStutter() {
  test_checker.Start("TestStutter");
  SliceSequencer s;
  SliceParameters p = Neutral();
  float previous_share = 0.0f;
  for (int setting = 0; setting < 5; ++setting) {
    p.breaks = 0.63f + 0.37f * float(setting) / 4.0f;
    int hits = 0;
    int repeated = 0;
    int fast = 0;
    s.Init();
    s.set_recorded(true);
    s.set_step_duration(0.125f);
    for (int bar = 0; bar < 200; ++bar) {
      vector<float> passes[2];
      for (int pass = 0; pass < 2; ++pass) {
        float end = 0.0f;
        for (int i = 0; i < 16; ++i) {
          s.StartStep(i, 16, false, p);
          CHECK(!s.recording_paused());
          for (int j = 0; j < s.num_events(); ++j) {
            const SliceEvent& e = s.event(j);
            CHECK(e.type == SLICE_EVENT_HIT);
            CHECK(fabsf(float(i) + e.time - end) < 1e-5f);
            // SEED also swaps slices.
            CHECK(bar || e.again || e.slice == i);
            end = float(i) + e.time + e.duration;
            passes[pass].push_back(float(i) + e.time);
            passes[pass].push_back(e.slice);
            ++hits;
            repeated += e.again;
            fast += e.duration < 0.9f;
          }
        }
        CHECK(fabsf(end - 16.0f) < 1e-5f);
      }
      CHECK(passes[0] == passes[1]);
      s.Mutate();
    }
    const float share = float(repeated) / float(hits);
    printf("Stutter %d: %d hits, %.2f repeated, %.2f fast\n", setting, hits,
        share, float(fast) / float(hits));
    CHECK(share > previous_share && (setting || fast * 10 < hits));
    previous_share = share;
  }

  // Any rhythm, size and tempo: never fast enough to sound like a note, and the
  // hits before and after a stutter are not missing.
  for (int i = 0; i < 3000; ++i) {
    p.density = Random::GetFloat();
    p.size = Size(2.0f * Random::GetFloat() - 1.0f);
    p.breaks = 0.63f + 0.37f * Random::GetFloat();
    const float step = 15.0f / (40.0f + 220.0f * Random::GetFloat());
    s.Init();
    s.set_step_duration(step);
    SliceSequencer reference;
    reference.Init();
    SliceParameters q = p;
    q.breaks = 0.0f;
    float end = -1.0f;  // Of the last stutter, or of the plain loop.
    for (int j = 0; j < 64; ++j) {
      s.StartStep(j, 16, false, p);
      reference.StartStep(j, 16, false, q);
      const bool stutters = s.num_events() && s.event(s.num_events() - 1).again
          && s.event(0).type == SLICE_EVENT_HIT;
      CHECK(!stutters || float(s.num_events()) / step <= 35.01f);
      CHECK(!reference.num_events() || s.num_events() ||
          end >= float(j + 1) - 1e-4f);
      for (int k = 0; k < s.num_events(); ++k) {
        const SliceEvent& e = s.event(k);
        CHECK(!k || e.time > s.event(k - 1).time);
        CHECK(e.duration > 0.0f && e.slice >= 0 && e.slice < 16);
        end = float(j) + e.time + e.duration;
      }
    }
  }

  // As heard: the hit which was recorded one loop before the stutter, and not
  // the one which has just replaced it. The plain loop then goes on in time.
  for (int media = 0; media < 4; ++media) {
    for (int i = 0; i < 4; ++i) {
      Rig r(media, true, 150.0);
      r.source = &LongHits;
      r.p.density = i & 1 ? 0.5f : 0.148f;
      r.p.size = Size(i & 1 ? 1.0f : 0.76f);
      r.p.breaks = i & 2 ? 1.0f : 0.7f;
      r.Run(20.0);
      s.Init();
      s.set_recorded(true);
      s.set_step_duration(0.1f);
      int right = 0;
      int wrong = 0;
      int repeats = 0;
      int source = 0;
      int worst = 0;
      for (size_t j = 0; j + 1 < r.pulses.size(); ++j) {
        s.StartStep(j % 256, 16, false, r.p);
        if (!s.num_events() || s.event(0).time > 0.0f) {
          continue;
        }
        if (!s.event(0).again) {
          source = j;
        } else {
          ++repeats;
        }
        if (j >= 40) {
          const int error = abs(HeardLong(r, j) - (source - 16) % 128);
          // Vintage and tape change the levels a bit. The newer recording is 16
          // away.
          worst = max(worst, error);
          ++(error <= (media == Processor::MEDIA_DIGITAL ? 0 : 10)
              ? right : wrong);
        }
      }
      printf("Quality %d, %d: %d repeats, right %d, wrong %d, "
          "largest error %d\n", media, i, repeats, right, wrong, worst);
      CHECK(repeats > 20 && right > 50 && wrong == 0);
    }
  }
}

void TestLongLoops() {
  test_checker.Start("TestLongLoops");
  const char* const names[] = { "dirty tape", "clean tape", "vintage", "digital" };
  for (int media = 0; media < 4; ++media) {
    for (int mono = 0; mono < 2; ++mono) {
      Rig r(media, mono, 120.0);
      r.p.loop = 256;
      r.Run(3.0);
      printf("%s, %s: %.1f bars at 120 BPM\n", names[media],
          mono ? "mono" : "stereo", processor.slicer_.loop() / 16.0);
      CHECK(processor.slicer_.loop() >= 16);
    }
  }

  // Four bars. Before they are recorded, the last ones fill the gaps.
  Rig r(Processor::MEDIA_DIGITAL, true, 170.0);
  r.source = &LongHits;
  r.p.loop = 64;
  const double bar = 60.0 / 170.0 * 4.0;
  r.Run(bar * 10.5);
  CHECK(processor.slicer_.loop() == 64);
  const size_t n = r.pulses.size();
  int wrong = 0;
  for (size_t i = 17; i < n - 1; ++i) {
    // The recording of a step ends when the next one starts.
    const int expected = i < 32 ? i - 16 : (i < 64 ? i - 32 : i - 64);
    if (i < 64) {
      wrong += (HeardLong(r, i) - int(i)) % 16 != 0;
    } else {
      wrong += abs(HeardLong(r, i) - expected % 128) > 1;
    }
  }
  printf("Four bars: %d wrong of %d\n", wrong, int(n) - 18);
  CHECK(wrong == 0);

  // Frozen, then shortened: the end of the recording. And back.
  r.frozen = true;
  r.Run(bar * 4.0);
  const size_t a = r.pulses.size();
  r.p.loop = 16;
  r.Run(bar * 2.0);
  const size_t b = r.pulses.size();
  r.p.loop = 64;
  r.Run(bar * 5.0);
  for (size_t i = a + 1; i + 17 < b; ++i) {
    CHECK(HeardLong(r, i) == HeardLong(r, i + 16));
    CHECK(HeardLong(r, i) > int(n) - 20 - 128 && HeardLong(r, i) >= int(n % 128) - 18);
  }
  int distinct = 0;
  for (size_t i = b + 1; i < b + 60; ++i) {
    distinct += HeardLong(r, i) != HeardLong(r, i + 16);
    CHECK(i + 64 >= r.pulses.size() - 1 || HeardLong(r, i) == HeardLong(r, i + 64));
  }
  CHECK(distinct > 50);
}

// PITCH on the left: only the last half of the loop, then the last quarter...
void TestWindow() {
  test_checker.Start("TestWindow");
  SliceSequencer s;
  s.Init();
  s.set_recorded(true);
  SliceParameters p = Neutral();
  for (int loop = 1; loop <= 256; loop *= 2) {
    int previous = loop;
    for (int i = 0; i <= 200; ++i) {
      p.breaks = -float(i) / 200.0f;
      s.StartStep(0, loop, false, p);
      const int window = loop - s.event(0).slice;
      if (i < 10) CHECK(window == loop);
      // Halves each time, and never skips one.
      CHECK(window == previous || window * 2 == previous);
      previous = window;
      if (i % 20 == 0) {
        for (int j = 0; j < 256; ++j) {
          s.StartStep(j, loop, false, p);
          CHECK(s.num_events() == 1 && !s.recording_paused());
          CHECK(s.event(0).slice == loop - window + j % window);
        }
      }
    }
    CHECK(previous == 1);
  }

  // Nothing else gets out of it, whatever the other knobs do.
  for (int i = 0; i < 4000; ++i) {
    p.breaks = -0.05f - 0.95f * (float(i % 4) + 0.5f) / 4.0f;
    p.density = Random::GetFloat();
    p.size = Size(2.0f * Random::GetFloat() - 1.0f);
    p.order = 2.0f * Random::GetFloat() - 1.0f;
    if (i % 5 == 0) { p.density = 0.5f; p.size = Size(i & 1 ? 1.0f : -1.0f); }
    if (i % 5 == 1) p.size = Size(i & 1 ? 1.0f : -1.0f);
    SetModulation(&p.order_modulation, 2.0f * Random::GetFloat() - 1.0f,
        3.0f * Random::GetFloat() - 1.5f, i & 1);
    if (i % 3 == 0) s.Mutate();
    for (int j = 0; j < 16; ++j) {
      s.StartStep(j, 16, false, p);
      for (int k = 0; k < s.num_events(); ++k) {
        const int slice = s.event(k).slice;
        CHECK(slice >= 16 - (8 >> (i % 4)) && slice < 16);
        CHECK(s.NextSlice(slice, i & 1) >= 16 - (8 >> (i % 4)));
        CHECK(s.NextSlice(slice, i & 1) < 16);
      }
    }
  }
  SetModulation(&p.order_modulation, 0.0f, 0.0f, false);

  // Every combination gives valid, ordered events.
  for (int i = 0; i < 40000; ++i) {
    p.density = Random::GetFloat();
    p.size = Size(2.0f * Random::GetFloat() - 1.0f);
    p.shape = 2.0f * Random::GetFloat() - 1.0f;
    p.breaks = 2.0f * Random::GetFloat() - 1.0f;
    p.order = 2.0f * Random::GetFloat() - 1.0f;
    SetModulation(&p.order_modulation, 2.0f * Random::GetFloat() - 1.0f,
        3.0f * Random::GetFloat() - 1.5f, i & 1);
    SetModulation(&p.breaks_modulation, 2.0f * Random::GetFloat() - 1.0f,
        3.0f * Random::GetFloat() - 1.5f, i & 2);
    if (i % 3 == 0) s.Mutate();
    if (i % 7 == 0) { p.density = 0.5f; p.size = Size(1.0f); }
    CountEvents(&s, p, i % 256, i % 256 + 1);
  }

  // As heard: the same recording again and again, renewed with each loop. With
  // hits on each step, longer ones, and the plain loop.
  const float densities[] = { 0.148f, 0.148f, 0.267f, 0.5f };
  const float sizes[] = { 0.76f, 0.8f, 0.76f, 1.0f };
  for (int i = 0; i < 4; ++i) {
    for (int setting = 0; setting < 4; ++setting) {
      const int window = 8 >> setting;
      Rig r(Processor::MEDIA_DIGITAL, false, 120.0);
      r.source = &LongHits;
      r.p.density = densities[i];
      r.p.size = Size(sizes[i]);
      r.Run(3.9);
      r.p.breaks = -0.05f - 0.95f * (float(setting) + 0.5f) / 4.0f;
      r.Run(12.0);
      int wrong = 0;
      int total = 0;
      for (size_t j = 33; j + 1 < r.pulses.size(); ++j) {
        const int step = j % 16;
        const int source = int(j) - step - window + step % window;
        wrong += abs(HeardLong(r, j) - source % 128) > 1;
        ++total;
      }
      // Back at noon, nothing is missing.
      const size_t back = r.pulses.size() / 4 * 4 + 5;
      r.p.breaks = 0.0f;
      r.Run(6.0);
      for (size_t j = back; j + 1 < r.pulses.size(); ++j) {
        wrong += abs(HeardLong(r, j) - int(j - 16) % 128) > 1;
        ++total;
      }
      printf("Window of %d steps, %d: %d wrong of %d\n", window, i, wrong, total);
      CHECK(wrong == 0 && r.Step(0) < 2.0f);
    }
  }

  // Frozen, in a long loop: the end, for as long as needed.
  Rig r(Processor::MEDIA_DIGITAL, true, 170.0);
  r.source = &LongHits;
  r.p.loop = 64;
  r.Run(144.0 * 15.0 / 170.0);
  r.frozen = true;
  r.p.breaks = -0.3f;  // A quarter: one bar.
  r.Run(1.0);
  const size_t a = r.pulses.size();
  r.Run(12.0);
  for (size_t j = a; j + 17 < r.pulses.size(); ++j) {
    CHECK(abs(HeardLong(r, j) - HeardLong(r, j + 16)) <= 1);
    CHECK(abs(HeardLong(r, j) - int(112 + j % 16)) <= 1);
  }
}

void TestRhythms() {
  test_checker.Start("TestRhythms");
  SliceSequencer s;
  s.Init();
  SliceParameters p = Neutral();
  p.size = Size(0.3f);  // Hits only: longer ones are prolonged by other events.
  // In two bars.
  const int divisions[] = { 128, 64, 32, 16, 8, 4, 2, 1 };
  for (int i = 0; i < 8; ++i) {
    p.density = 0.475f * (float(i) + 0.5f) / 8.0f;
    CHECK(CountEvents(&s, p, 0, 32) == divisions[i]);
    CHECK(CountEvents(&s, p, 32, 64) == divisions[i]);
  }
  p.density = 0.5f;
  CHECK(CountEvents(&s, p, 0, 64) == 0);
  const int patterns[] = { 3, 5, 5, 5, 6, 7, 9, 11, 13, 18, 36 };
  for (int i = 0; i < 11; ++i) {
    p.density = 0.525f + 0.475f * (float(i) + 0.5f) / 11.0f;
    CHECK(CountEvents(&s, p, 0, 16) == patterns[i]);
  }

  p = Neutral();
  p.density = 0.0f;
  CHECK(CountEvents(&s, p, 0, 16) == 64);
}

static Echo echo;

// Runs the delay alone, by blocks of 0.25ms.
vector<float> RunEcho(float amount, double rate, double seconds,
    float (*source)(double)) {
  vector<float> out;
  const int size = int(rate) / 4000;
  for (long t = 0; t < long(seconds * rate); ) {
    FloatFrame block[12];
    for (int i = 0; i < size; ++i, ++t) {
      block[i].l = source(t / rate);
      block[i].r = -block[i].l;
    }
    echo.Process(amount, block, size);
    for (int i = 0; i < size; ++i) {
      CHECK(block[i].l == -block[i].r);
      out.push_back(block[i].l);
    }
  }
  return out;
}

float PeakIn(const vector<float>& x, double rate, double from, double to) {
  float peak = 0.0f;
  for (long i = long(from * rate); i < long(to * rate); ++i) {
    peak = max(peak, fabsf(x[i]));
  }
  return peak;
}

float Blip(double t) {
  return t < 0.05 ? float(0.2 * sin(t * 2 * M_PI * 440.0) *
      sin(t / 0.05 * M_PI)) : 0.0f;
}

float Tone(double t) { return float(0.3 * sin(t * 2 * M_PI * 110.0)); }

void TestEcho() {
  test_checker.Start("TestEcho");
  const double rates[] = { 24000.0, 32000.0, 48000.0 };
  const float knob[] = { 0.0f, 0.3f, 0.5f, 0.8f, 1.0f };
  for (int r = 0; r < 3; ++r) {
    const double rate = rates[r];
    for (int k = 0; k < 5; ++k) {
      echo.Init(rate);
      echo.set_time(3, 0.125f);
      const vector<float> x = RunEcho(knob[k], rate, 12.0, &Blip);
      float peak[31];
      for (int i = 0; i < 31; ++i) {
        const double start = i * 0.375;
        peak[i] = PeakIn(x, rate, start, start + 0.055);
        // Silence between the repeats.
        CHECK(PeakIn(x, rate, start + 0.08, start + 0.36) < 0.02f);
      }
      printf("%.0f Hz, FEEDBACK %.1f: %.3f, then %.3f %.3f %.3f ... %.3f\n",
          rate, knob[k], peak[0], peak[1], peak[2], peak[3], peak[30]);
      CHECK(fabsf(peak[0] - 0.2f) < 0.01f);
      if (k == 0) {
        CHECK(peak[1] == 0.0f);
      } else if (k < 4) {
        for (int i = 2; i < 31; ++i) CHECK(peak[i] <= peak[i - 1]);
        CHECK(peak[30] < (k == 3 ? 0.02f : 0.001f));
      } else {
        CHECK(peak[30] > peak[1] && peak[30] < 1.0f);
      }
    }
    // Loud and long: bounded.
    echo.Init(rate);
    echo.set_time(1, 0.05f);
    const vector<float> x = RunEcho(1.0f, rate, 30.0, &Tone);
    CHECK(PeakIn(x, rate, 0.0, 30.0) < 1.4f);
    // No click when the time changes, whatever it becomes.
    float step = 0.0f;
    for (int i = 0; i < 60; ++i) {
      echo.set_time(1 + i % 4, 0.03f + 0.011f * float(i * 7 % 13));
      const vector<float> y = RunEcho(0.6f, rate, 0.1, &Tone);
      for (size_t j = i ? 1 : y.size(); j < y.size(); ++j) {
        step = max(step, fabsf(y[j] - y[j - 1]));
      }
    }
    printf("%.0f Hz: largest step %.4f\n", rate, step);
    CHECK(step < 2.0f * 1.3f * 2.0f * float(M_PI) * 110.0f / float(rate));
  }

  // The spacing follows DENSITY and the clock.
  const float densities[] = { 0.0f, 0.148f, 0.267f, 0.327f, 0.46f, 0.5f, 0.55f,
      0.8f, 0.88f, 1.0f };
  const int steps[] = { 1, 3, 3, 3, 3, 3, 4, 3, 2, 1 };
  for (int media = 0; media < 4; ++media) {
    for (int i = 0; i < 10; ++i) {
      Rig r(media, false, 125.0);
      r.source = &Hits;
      r.p.density = densities[i];
      r.Run(1.5);
      const float wanted = steps[i] * 0.12f * processor.echo_.sample_rate();
      CHECK(fabsf(processor.echo_.delay() - wanted) < 6.0f);
    }
    // One step less when it doesn't fit.
    Rig r(media, false, 70.0);
    r.p.density = 0.55f;
    r.Run(3.0);
    const float step = 60.0f / 70.0f / 4.0f * processor.echo_.sample_rate();
    const int expected = media == Processor::MEDIA_VINTAGE_DIGITAL ? 4 : 3;
    CHECK(fabsf(processor.echo_.delay() - expected * step) < 12.0f);
  }
  {
    // A swung clock doesn't change it on each step.
    Rig r(Processor::MEDIA_DIGITAL, false, 120.0);
    r.Run(1.0);
    int changes = 0;
    int previous = 0;
    for (int i = 0; i < 40; ++i) {
      r.period = i & 1 ? 4000.0 : 8000.0;
      r.Run(0.125);
      changes += i > 8 && processor.echo_.delay() != previous;
      previous = processor.echo_.delay();
    }
    printf("Swung clock: %d changes, %d samples\n", changes, previous);
    CHECK(changes == 0 && abs(previous - 9000) < 60);
  }

  // Frozen: the tail goes on after the last hit, and the loop is intact.
  Rig r(Processor::MEDIA_DIGITAL, false, 120.0);
  r.source = &Hits;
  r.Run(5.0);
  r.frozen = true;
  r.feedback = 0.7f;
  r.Run(4.0);
  r.clock_on = false;
  r.Run(0.5);
  const float early = r.Peak(r.t - 9600, r.t);
  r.Run(1.0);
  const float later = r.Peak(r.t - 9600, r.t);
  r.Run(6.0);
  const float end = r.Peak(r.t - 9600, r.t);
  printf("Tail after the clock stops: %.4f %.4f %.4f\n", early, later, end);
  CHECK(early > 0.05f && later < early && later > 0.01f && end < 0.01f);
  r.feedback = 0.0f;
  r.clock_on = true;
  r.Run(1.0);
  const size_t first = r.pulses.size();
  r.Run(3.0);
  for (size_t i = first; i + 1 < r.pulses.size(); ++i) {
    CHECK(i == first || Heard(r, i) == (Heard(r, i - 1) + 1) % 16);
  }
}

int main() {
  InitTestFpu();
  setbuf(stdout, NULL);
  TestRhythms();
  TestVariations();
  TestAttenurandomizers();
  TestOrder();
  TestStuck();
  TestStutter();
  TestLongLoops();
  TestWindow();
  TestTransparency();
  TestTiming();
  TestOffsetFreezeAndDivisions();
  TestStopAndRestart();
  TestInfinite();
  TestSize();
  TestShape();
  TestNoClicks();
  TestFeedbackIsBounded();
  TestEcho();
  TestFrozenWithoutClock();
  TestSlowTempo();
  TestTapTempo();
  printf("%d failures\n", test_checker.failures());
  return test_checker.failures() ? 1 : 0;
}
