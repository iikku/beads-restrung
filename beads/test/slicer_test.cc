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
// Clocked slicer: clock, sequencer, and audio through the whole processor.

#include "beads/test/test_fpu.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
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

SliceParameters Neutral() {
  SliceParameters p;
  memset(&p, 0, sizeof(p));
  p.density = 0.148f;  // 1/16
  p.size = 0.6f;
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
    Rig r(media, false, 137.0);
    r.source = &Hits;
    r.p.size = 0.3f;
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
    // Wow and flutter move the attacks of the lowest quality.
    const bool tape = media == Processor::MEDIA_DIRTY_TAPE;
    CHECK(highest * 1000.0 / r.rate() < (tape ? 9.0 : 6.0));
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
  r.p.size = 0.3f;
  r.p.offset = 3.5f / 16.0f;
  r.Run(5.0);
  bool ok = true;
  for (size_t i = 34; i + 1 < r.pulses.size(); ++i) {
    ok = ok && Heard(r, i) == int((i + 3) % 16);
  }
  CHECK(ok);

  // The loop is still there after a long time, whenever it was frozen.
  r.p.offset = 0.0f;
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
  r.p.size = 0.3f;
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
    r.p.size = 1.0f;
    r.p.shape = -1.0f;  // No hits, no envelope.
    r.Run(6.0);
    const long bar = 4800 * 16;
    float error = 0.0f;
    for (long i = 2 * bar + 1000; i < long(r.out.size()); ++i) {
      error = max(error, fabsf(r.out[i] - kWet * r.in[i - bar - 215]));
    }
    CHECK(error < 0.001f);
    // Back to silence.
    r.p.size = 0.8f;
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
    r.p.size = 1.0f;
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
    // One hit per bar, and none in the last bar: the bar is played in full.
    Rig r(Processor::MEDIA_DIGITAL, false, 140.0);
    r.source = &Hits;
    r.p.density = 0.475f * 6.5f / 8.0f;
    r.p.fill = -1.0f;
    r.p.size = 1.0f;
    r.Run(18.0);
    bool ok = true;
    for (size_t i = 34; i + 1 < r.pulses.size(); ++i) {
      ok = ok && Heard(r, i) == int(i % 16);
    }
    CHECK(ok);
  }
  // Without gaps, also in reverse, and with late hits.
  for (int i = 0; i < 8; ++i) {
    Rig r(Processor::MEDIA_DIGITAL, false, i & 1 ? 90.0 : 170.0);
    r.source = &Sine;
    r.p.size = i & 2 ? -1.0f : 1.0f;
    r.p.density = i & 4 ? 0.475f * 7.5f / 8.0f : 0.5f;
    r.p.deviation = i & 4 ? -1.0f : 0.0f;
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

// SHAPE on the left: quieter and quieter, faster and faster.
void TestBounce() {
  test_checker.Start("TestBounce");
  SliceSequencer s;
  s.Init();
  SliceParameters p = Neutral();
  const float densities[] = { 0.267f, 0.327f, 0.208f, 0.148f, 0.0891f };
  const int spans[] = { 4, 4, 2, 1, 1 };
  const int steps[] = { 4, 8, 2, 1, 1 };
  for (int d = 0; d < 5; ++d) {
    p.density = densities[d];
    int previous_count = 0;
    for (int i = 1; i <= 10; ++i) {
      p.shape = -0.1f * float(i);
      vector<float> time;
      vector<float> gain;
      for (int j = 0; j < 64; ++j) {
        s.StartStep(j, 16, false, p);
        for (int k = 0; k < s.num_events() && j < steps[d]; ++k) {
          time.push_back(float(j) + s.event(k).time);
          gain.push_back(s.event(k).gain);
          CHECK(s.event(k).slice == 0);
        }
      }
      if (d == 4) {
        continue;
      }
      CHECK(int(time.size()) - 1 >= previous_count);
      previous_count = int(time.size()) - 1;
      CHECK(time[0] == 0.0f && gain[0] == 1.0f);
      CHECK(time.back() < float(spans[d]));
      for (size_t k = 1; k < time.size(); ++k) {
        CHECK(gain[k] < gain[k - 1]);
        CHECK(k < 2 || time[k] - time[k - 1] < time[k - 1] - time[k - 2]);
      }
    }
    printf("1 hit per %d steps: up to %d bounces\n", steps[d], previous_count);
    CHECK(d == 4 || previous_count >= 4);
  }
  // Noon, and rolls: no bounces.
  p.density = 0.148f;
  p.shape = 0.0f;
  CHECK(CountEvents(&s, p, 0, 64) == 64);
  // The next hit is never preceded by a bounce with the same time.
  p.shape = -1.0f;
  p.swing = 1.0f;
  p.deviation = -1.0f;
  for (int i = 0; i <= 50; ++i) {
    p.density = float(i) / 50.0f;
    CountEvents(&s, p, 0, 64);
  }

  // As heard: a hit on each beat, then the same one, less and less loud.
  Rig r(Processor::MEDIA_DIGITAL, false, 120.0);
  r.source = &Hits;
  r.p.density = 0.267f;
  r.p.size = 0.3f;
  r.p.shape = -0.99f;
  r.Run(6.0);
  const long beat = r.pulses[36];
  const float level = r.Peak(beat, beat + 1000);
  const float ratio = 0.5f + 0.3f * (0.94f / 0.95f);
  const float first = 24000.0f * (1.0f - ratio);
  CHECK(fabsf(r.Peak(beat + long(first), beat + long(first) + 1000) -
      ratio * level) < 0.02f * level);
  CHECK(fabsf(r.Peak(beat + long(first * (1.0f + ratio)),
      beat + long(first * (1.0f + ratio)) + 1000) -
      ratio * ratio * level) < 0.02f * level);
}

// SHAPE on the right: repeats alternate between left and right.
void TestLeak() {
  test_checker.Start("TestLeak");
  for (int mono = 0; mono < 2; ++mono) {
    Rig r(Processor::MEDIA_DIGITAL, mono, 60.0);
    r.source = &Sine;
    r.p.density = 0.148f;
    r.p.size = 0.6f;
    r.p.shape = 0.3f;  // 3 repeats.
    r.Run(6.0);
    bool same = true;
    for (size_t i = 0; i < r.out.size(); ++i) {
      same = same && fabsf(r.out[i] - r.right[i]) < 1e-6f;
    }
    CHECK(same);
    r.p.shape = 1.0f;
    r.Run(8.0);
    // 250ms per step, 8 repeats of 1500 samples, 110 Hz: 436 per cycle.
    const long start = r.pulses[r.pulses.size() - 3];
    for (int i = 0; i < 8; ++i) {
      float peak[2] = { 0.0f, 0.0f };
      for (long j = start + 1500 * i + 700; j < start + 1500 * (i + 1); ++j) {
        peak[0] = max(peak[0], fabsf(r.out[j]));
        peak[1] = max(peak[1], fabsf(r.right[j]));
      }
      const float wanted_l = i == 0 || (i & 1) ? 1.0f : 0.25f;
      const float wanted_r = i & 1 ? 0.25f : 1.0f;
      CHECK(fabsf(peak[0] / 0.3f - wanted_l) < 0.05f);
      CHECK(fabsf(peak[1] / 0.3f - wanted_r) < 0.05f);
    }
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
      for (int i = 0; i < 400; ++i) {
        float* values = &r.p.density;
        for (int j = 0; j < 9; ++j) {
          if (Random::GetFloat() < 0.3f) {
            values[j] = j < 2
                ? Random::GetFloat() : 2.0f * Random::GetFloat() - 1.0f;
          }
        }
        if (Random::GetFloat() < 0.2f) {
          r.p.density = 0.5f;
        }
        if (Random::GetFloat() < 0.3f) {
          r.p.size = Random::GetFloat() < 0.5f ? 1.0f : -1.0f;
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
    r.p.disorder = 1.0f;
    r.Run(40.0);
    CHECK(r.Peak(0, r.t) <= 1.0f && r.Step(0) < 2.0f);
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
  vector<int> previous = base;
  for (int i = 0; i <= 20; ++i) {
    p.disorder = float(i) / 20.0f;
    const vector<int> pattern = Pattern(&s, p, 1);
    bool kept = true;
    for (int j = 0; j < 16; ++j) {
      // Once moved, a step stays as it is.
      kept = kept && (previous[j] == j || previous[j] == pattern[j]);
    }
    CHECK(kept);
    previous = pattern;
  }
  CHECK(Diff(base, previous) >= 12);
  CHECK(Pattern(&s, p, 1) == previous);

  p.disorder = 0.0f;
  CHECK(Pattern(&s, p, 1) == base);
  s.Mutate();
  const vector<int> mutated = Pattern(&s, p, 1);
  CHECK(Diff(base, mutated) >= 1);
  CHECK(Pattern(&s, p, 1) == mutated);
  s.Restore();
  CHECK(Pattern(&s, p, 1) == base);

  // Evolves by itself, then holds.
  p.evolution = 0.8f;
  Pattern(&s, p, 8);
  p.evolution = 0.0f;
  const vector<int> evolved = Pattern(&s, p, 1);
  CHECK(Diff(base, evolved) >= 1 && Pattern(&s, p, 1) == evolved);
  // Or goes back to the base pattern in the first bar of each phrase.
  p.evolution = -1.0f;
  const vector<int> phrases = Pattern(&s, p, 8);
  CHECK(vector<int>(phrases.begin() + 64, phrases.begin() + 80) == base);
  CHECK(vector<int>(phrases.begin() + 48, phrases.begin() + 64) != base);
}

void TestRhythms() {
  test_checker.Start("TestRhythms");
  SliceSequencer s;
  s.Init();
  SliceParameters p = Neutral();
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
  const float fills[] = { -1.0f, -0.5f, 0.0f, 0.2f, 0.4f, 0.7f, 1.0f };
  const int expected[] = { 48, 56, 64, 66, 68, 76, 80 };
  for (int i = 0; i < 7; ++i) {
    p.fill = fills[i];
    CHECK(CountEvents(&s, p, 0, 48) == 48);
    const int hits = 48 + CountEvents(&s, p, 48, 64);
    CHECK(hits == expected[i]);
  }
  p.fill = 0.0f;
  p.shape = 1.0f;
  CHECK(CountEvents(&s, p, 0, 16) == 128);
  p.density = 0.0f;
  p.swing = p.disorder = p.deviation = 1.0f;
  CHECK(CountEvents(&s, p, 0, 16) == 512);

  // A fill never slows down a fast rhythm.
  p = Neutral();
  p.density = 0.0f;
  p.fill = 0.2f;
  CHECK(CountEvents(&s, p, 0, 64) == 256);
}

int main() {
  InitTestFpu();
  setbuf(stdout, NULL);
  TestRhythms();
  TestVariations();
  TestTransparency();
  TestTiming();
  TestOffsetFreezeAndDivisions();
  TestStopAndRestart();
  TestInfinite();
  TestBounce();
  TestLeak();
  TestNoClicks();
  TestFeedbackIsBounded();
  TestFrozenWithoutClock();
  TestSlowTempo();
  TestTapTempo();
  printf("%d failures\n", test_checker.failures());
  return test_checker.failures() ? 1 : 0;
}
