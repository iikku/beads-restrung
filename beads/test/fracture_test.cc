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
// FRACTURE: fixed input gain, no wavetable synth, lower grain limit. Runs the
// firmware entry point on the host hardware stubs.

#include "beads/test/test_fpu.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <sys/mman.h>

#include "beads/test/test_checker.h"

#define private public
#define protected public
#include "beads/background_buffer_backup.h"
#include "beads/calibrator.h"
#include "beads/cv_reader.h"
#include "beads/dsp/processor.h"
#include "beads/factory_test.h"
#include "beads/gain_control.h"
#include "beads/ui.h"
#undef protected
#undef private

using namespace beads;
using namespace stmlib;

bool test_down[4];
uint32_t test_writes;
TIM_TypeDef test_tim[3];
namespace stmlib {
SystemClock system_clock;
}  // namespace stmlib
namespace beads {
CvChannel::CvChannel() { }
CvChannel::~CvChannel() { }
PotChannel::PotChannel() { }
PotChannel::~PotChannel() { }
bool test_probe;
bool test_freeze_input;
bool test_seed_input;
uint16_t CvAdc::values_[CV_ADC_CHANNEL_LAST];
uint16_t PotsAdc::values_[POTS_ADC_CHANNEL_LAST];
}  // namespace beads

extern BackgroundBufferBackup background_buffer_backup;
extern Codec codec;
extern FactoryTest factory_test;
extern GainControl gain_control;
extern NormalizationDetector normalization_detector;
extern Processor processor;
extern Settings settings;
extern Ui ui;
extern int codec_transition_frames;
extern volatile bool ready;
void Init();
void MonitorStateChange();
extern "C" void SysTick_Handler();

template<typename T>
void PowerOnObject(T* object) {
  object->~T();
  memset(static_cast<void*>(object), 0, sizeof(T));
  new (object) T;
}

// A module with a constant signal, or nothing, in each audio input.
struct Module {
  bool left;
  bool right;
  float level;
  Codec::Frame out[kMaxCodecBlockSize];
  int32_t peak;

  Module(uint8_t media, uint8_t stored_gain)
      : left(false), right(false), level(0.0f), peak(0) {
    TestFlashRepairAll();
    memset(reinterpret_cast<void*>(0x08100000), 255, 0x100000);
    PowerOnObject(&settings);
    settings.Init(false);
    settings.mutable_state()->media = media;
    settings.mutable_state()->gain = stored_gain;
    settings.SaveState();
    std::fill(CvAdc::values_, CvAdc::values_ + CV_ADC_CHANNEL_LAST, 32768);
    std::fill(
        PotsAdc::values_, PotsAdc::values_ + POTS_ADC_CHANNEL_LAST, 32768);
    PotsAdc::values_[POTS_ADC_CHANNEL_FEEDBACK] = 0;
    PotsAdc::values_[POTS_ADC_CHANNEL_REVERB] = 0;
    PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 0;
    ready = false;
    PowerOnObject(&background_buffer_backup);
    PowerOnObject(&codec);
    PowerOnObject(&factory_test);
    PowerOnObject(&gain_control);
    PowerOnObject(&normalization_detector);
    PowerOnObject(&processor);
    PowerOnObject(&settings);
    PowerOnObject(&ui);
    codec_transition_frames = 0;
    std::fill(test_down, test_down + 4, false);
    test_freeze_input = test_seed_input = false;
    Init();
  }

  void Run(int milliseconds) {
    while (milliseconds--) {
      // As the main loop, less the call to WasteCPUCycles.
      ui.DoEvents();
      factory_test.DoEvents();
      MonitorStateChange();
      background_buffer_backup.Process(ui.freeze_led_state());
      for (int i = 0; i < 4; ++i) {
        Block();
      }
      SysTick_Handler();
    }
  }

  void Block() {
    Codec::Frame in[kMaxCodecBlockSize];
    Codec::Event events[kMaxCodecBlockSize];
    // Open jacks read the normalization probe.
    for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
      CvAdc::values_[i] = test_probe ? 16000 : 32768;
    }
    const int32_t probe = test_probe ? 1 : -1;
    for (size_t i = 0; i < codec.block_size_; ++i) {
      in[i].l = left ? int32_t(level * 2147483648.0f) : probe;
      in[i].r = right ? int32_t(level * 2147483648.0f) : probe;
      events[i] = Codec::Event((test_probe ? Codec::EVENT_SEED : 0) | \
          (test_freeze_input ? Codec::EVENT_FREEZE : 0));
    }
    if (codec.callback_) {
      codec.callback_(events, in, out, codec.block_size_);
      for (size_t i = 0; i < codec.block_size_; ++i) {
        peak = std::max(peak, std::abs(out[i].l));
      }
    }
  }

  float output() const { return float(out[0].l) / 2147483648.0f; }

  void Press(Switch s, int milliseconds) {
    test_down[s] = true;
    Run(milliseconds);
    test_down[s] = false;
    Run(800);
  }
};

void TestUnityGain() {
  test_checker.Start("TestUnityGain");
  GainControl gain;
  gain.Init(48000.0f);
  Codec::Frame in[12];
  FloatFrame out[12];
  const float levels[] = { 1e-4f, 0.01f, 0.25f, 0.9f, 0.999f };
  for (int l = 0; l < 5; ++l) {
    for (int i = 0; i < 12; ++i) {
      in[i].l = int32_t(levels[l] * 2147483648.0f);
      in[i].r = -in[i].l / 2;
    }
    bool exact = true;
    // Ten seconds: long enough for any automatic gain to show.
    for (int block = 0; block < 40000; ++block) {
      gain.Process(true, false, false, in, out, 12);
      for (int i = 0; i < 12; ++i) {
        exact = exact && out[i].l == float(in[i].l) / 2147483648.0f && \
            out[i].r == float(in[i].r) / 2147483648.0f;
      }
    }
    CHECK(exact);
    CHECK((gain.vu_meter() == 255) == (levels[l] > 0.95f));
  }
  gain.Process(true, false, true, in, out, 12);
  CHECK(out[0].l == out[0].r && out[0].l > 0.9f);
  gain.Process(true, true, false, in, out, 12);
  CHECK(out[0].l == out[0].r && out[0].l < 0.0f);
  gain.Process(true, true, true, in, out, 12);
  CHECK(out[0].l == 0.0f && out[0].r == 0.0f && gain.vu_meter() == 0);
}

// The gain stored by another firmware has no effect, at any quality.
void TestStoredGainIgnored() {
  test_checker.Start("TestStoredGainIgnored");
  for (int media = 0; media < 4; ++media) {
    for (int stored = 0; stored < 2; ++stored) {
      Module m(media, stored ? 200 : 0);
      m.left = m.right = true;
      m.level = 0.05f;
      m.Run(8000);
      CHECK(processor.media() == media);
      // The dry signal is mixed at 0.75. Dirty tape is mu-law encoded.
      CHECK(fabsf(m.output() - 0.05f * 0.75f) < 0.001f);
      CHECK(settings.state().gain == (stored ? 200 : 0));
    }
  }
}

void TestNothingPatched() {
  test_checker.Start("TestNothingPatched");
  Module m(3, 0);
  // Grains at a high rate, fully wet, with reverb: the synth would be heard.
  PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 60000;
  PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 65535;
  PotsAdc::values_[POTS_ADC_CHANNEL_REVERB] = 32768;
  m.Run(1000);
  CHECK(normalization_detector.no_input());
  CHECK(codec.callback_ != NULL && !processor.mono());
  const int starts = codec.starts_ + codec.restarts_;
  CHECK(starts == 1);
  m.Run(30000);
  CHECK(m.peak == 0);
  CHECK(codec.starts_ + codec.restarts_ == starts);
  // The quality button still works.
  m.Press(SWITCH_MEDIA, 50);
  CHECK(settings.state().media == 2 && processor.media() == 2);
  CHECK(codec.sample_rate_ == 48000 || codec.sample_rate_ == 32000 ||
        codec.sample_rate_ == 24000);
  CHECK(codec.sample_rate_ == int(processor.sample_rate()));
}

// Unplugging the input keeps the layout, and plays what was recorded.
void TestUnplugging() {
  test_checker.Start("TestUnplugging");
  for (int freeze = 0; freeze < 2; ++freeze) {
    Module m(3, 0);
    PotsAdc::values_[POTS_ADC_CHANNEL_DENSITY] = 60000;
    PotsAdc::values_[POTS_ADC_CHANNEL_DRY_WET] = 65535;
    // Within the few seconds recorded, not in the empty part of the buffer.
    PotsAdc::values_[POTS_ADC_CHANNEL_TIME] = 4000;
    m.left = true;
    m.level = 0.3f;
    m.Run(4000);
    CHECK(processor.mono());
    const int restarts = codec.restarts_;
    test_freeze_input = freeze;
    m.Run(100);
    m.left = false;
    m.Run(freeze ? 15000 : 1000);
    CHECK(normalization_detector.no_input() && processor.mono());
    CHECK(codec.restarts_ == restarts);
    for (int second = 0; freeze && second < 5; ++second) {
      m.peak = 0;
      m.Run(1000);
      CHECK(m.peak > 100000000);
    }
    m.left = true;
    m.Run(1000);
    CHECK(processor.mono() && codec.restarts_ == restarts);
  }
}

void TestQualityButton() {
  test_checker.Start("TestQualityButton");
  Module m(3, 77);
  m.left = m.right = true;
  m.level = 0.1f;
  m.Run(1000);
  // A long press does nothing.
  m.Press(SWITCH_MEDIA, 2500);
  CHECK(settings.state().media == 3 && settings.state().gain == 77);
  // Nor does turning FEEDBACK with the button held, which stays FEEDBACK.
  test_down[SWITCH_MEDIA] = true;
  m.Run(100);
  for (int i = 0; i <= 50; ++i) {
    PotsAdc::values_[POTS_ADC_CHANNEL_FEEDBACK] = i * 1000;
    m.Run(10);
  }
  m.Run(200);
  CHECK(settings.state().gain == 77);
  CHECK(ui.mix_parameter(Ui::MIX_PARAMETER_FEEDBACK) > 0.6f);
  m.Run(1000);
  test_down[SWITCH_MEDIA] = false;
  m.Run(500);
  CHECK(settings.state().media == 3);
  m.Press(SWITCH_MEDIA, 50);
  CHECK(settings.state().media == 2 && processor.media() == 2);
}

void TestGrainLimit() {
  test_checker.Start("TestGrainLimit");
  static uint8_t buffer_1[512 * 1024];
  static uint8_t buffer_2[256 * 1024];
  static uint16_t reverb[32768];
  static Processor p;
  uint8_t* buffers[] = { buffer_1, buffer_1 + 256 * 1024, buffer_2 };
  for (int media = 0; media < 4; ++media) {
    p.Init(buffers, reverb);
    p.Configure(Processor::Media(media), false);
    const int size = int(p.sample_rate()) / 4000;
    int most = 0;
    bool finite = true;
    for (int block = 0; block < 4000 * 12; ++block) {
      Parameters parameters;
      memset(static_cast<void*>(&parameters), 0, sizeof(parameters));
      parameters.size.base = 0.92f;
      parameters.time.base = 0.4f;
      parameters.shape.base = 0.5f;
      parameters.pitch.base = 24.0f;
      ModulatedParameter density;
      density.base = 0.98f;
      density.cv = 0.0f;
      Processor::MixParameters mix;
      mix.feedback = 0.5f;
      mix.dry_wet = 1.0f;
      mix.reverb_amount = 0.5f;
      mix.output_gate = false;
      FloatFrame in[24];
      FloatFrame out[24];
      bool freeze[24];
      for (int i = 0; i < size; ++i) {
        in[i].l = in[i].r = 0.5f * sinf(float(block * size + i) * 0.03f);
        freeze[i] = false;
      }
      p.Process(SEED_BUTTON_STATE_LOCKED, NULL, freeze, density, parameters,
          mix, in, out, size);
      for (int i = 0; i < size; ++i) {
        finite = finite && std::isfinite(out[i].l) && std::isfinite(out[i].r);
      }
      const int active =
          media == Processor::MEDIA_DIGITAL
              ? p.processor_digital_.granular_player_.CountActiveGrains()
          : media == Processor::MEDIA_VINTAGE_DIGITAL
              ? p.processor_vintage_digital_.granular_player_.CountActiveGrains()
          : media == Processor::MEDIA_CLEAN_TAPE
              ? p.processor_clean_tape_.granular_player_.CountActiveGrains()
              : p.processor_dirty_tape_.granular_player_.CountActiveGrains();
      most = std::max(most, active);
    }
    printf("Quality %d: at most %d grains\n", media, most);
    CHECK(finite);
    CHECK(most > kMaxNumGrains - 4 && most <= kMaxNumGrains);
  }
}

int main() {
  InitTestFpu();
  setbuf(stdout, NULL);
  void* flash = mmap(reinterpret_cast<void*>(0x08100000), 0x100000,
      PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
  if (flash == MAP_FAILED) return 2;
  TestUnityGain();
  TestStoredGainIgnored();
  TestNothingPatched();
  TestUnplugging();
  TestQualityButton();
  TestGrainLimit();
  printf("%d failures\n", test_checker.failures());
  return test_checker.failures() ? 1 : 0;
}
