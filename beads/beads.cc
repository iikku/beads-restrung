// Copyright 2017-2021 Emilie Gillet.
//
// Author: Emilie Gillet (emilie.o.gillet@gmail.com)
// Author: Frédéric Meslin (fred@fredslab.net)
// Author: Oliver Rockstedt (info@sourcebox.de)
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

#include <algorithm>

#ifdef DWT_CALIBRATION
#include "beads/dwt_calibration.h"
#endif  // DWT_CALIBRATION

#include "beads/background_buffer_backup.h"
#include "beads/calibrator.h"
#include "beads/cv_reader.h"
#include "beads/drivers/codec.h"
#include "beads/drivers/debug_pin.h"
#include "beads/drivers/freeze_input.h"
#include "beads/drivers/seed_input.h"
#include "beads/drivers/system.h"
#include "beads/drivers/watchdog.h"
#include "beads/dsp/processor.h"
#include "beads/factory_test.h"
#include "beads/gain_control.h"
#include "beads/load_meter.h"
#include "beads/normalization_detector.h"
#include "beads/settings.h"
#include "beads/ui.h"

using namespace std;
using namespace beads;
using namespace stmlib;

const int kBlockRate = 4000;
const float kCodecFadeStep = 1.0f / (0.01f * kBlockRate);

const bool skip_factory_test = false;

uint8_t delay_buffer_1[512 * 1024] __attribute__ ((section (".ramd1")));
uint8_t delay_buffer_2[256 * 1024] __attribute__ ((section (".ramd2")));
uint16_t reverb_buffer[32768] __attribute__ ((section (".ramd3")));

BackgroundBufferBackup background_buffer_backup;
Calibrator calibrator;
CvReader cv_reader;
Codec codec;
FactoryTest factory_test;
FreezeInput freeze_input;
GainControl gain_control;
NormalizationDetector normalization_detector;
Processor processor;
SeedInput seed_input;
Settings settings;
Ui ui;

#ifdef LOAD_METER
volatile load_meter::State load_meter::state;
#endif  // LOAD_METER

volatile bool ready = false;

// #define PROFILE_INTERRUPT

// How far the start-up got, shown by the fault cue: one ASSIGN LED per stage.
enum BootStage {
  BOOT_STAGE_HARDWARE,
  BOOT_STAGE_SETTINGS,
  BOOT_STAGE_FROZEN_BUFFER,
  BOOT_STAGE_RUNNING
};

volatile uint8_t boot_stage = BOOT_STAGE_HARDWARE;

// Quality LED red, not the updater's white, until the watchdog restarts.
// Registers only, as Leds::Write would set them: little code to be damaged.
void ShowFault() {
  const uint32_t on = 191;
  TIM1->CCR1 = 0;  // The RGB LED sinks current.
  TIM1->CCR2 = 255;
  TIM1->CCR3 = 255;
  TIM3->CCR1 = 0;
  TIM3->CCR2 = 0;
  TIM3->CCR3 = 0;
  TIM4->CCR2 = boot_stage > 0 ? on : 0;
  TIM4->CCR3 = boot_stage > 1 ? on : 0;
  TIM4->CCR4 = boot_stage > 2 ? on : 0;
}

extern "C" {
  
void SysTick_Handler() {
  // Takes about 2µs to complete
  HAL_IncTick();
  Watchdog::Reload();
  if (!ready) {
    return;
  }
  ui.Poll();
  if (!skip_factory_test) {
    factory_test.Poll();
  }
}

void HardFault_Handler() {
  ShowFault();
  while (1);
}

void MemManage_Handler() {
  HardFault_Handler();
}

void BusFault_Handler() {
  HardFault_Handler();
}

void UsageFault_Handler() {
  HardFault_Handler();
}

}


// This counter is used to temporarily blank the codec output and disable
// the level meter while the normalization detection system is still catching
// up with a codec restart.
int codec_transition_frames;
// The running rate, or 0 while stopped.
int codec_sample_rate;
int codec_retry_sample_rate;
Codec::FillBufferCallback codec_retry_callback;
uint32_t codec_retry_time;
// Set by main before it restarts the codec: the output fades out first.
volatile bool codec_fade;
volatile float codec_fade_gain;
float codec_fade_previous_gain;

GateFlags previous_seed;
SliceParameters slice_parameters;
stmlib::DelayLine<Codec::Event, 256> event_delay;

inline void ReadModulation(
    PotsAdcChannel pot,
    CvAdcChannel cv,
    NormalizationDetectorChannel normalization,
    float scale,
    SliceModulation* modulation) {
  modulation->attenuverter = cv_reader.pot(pot);
  modulation->cv = cv_reader.cv(cv) * scale;
  modulation->has_cv = !normalization_detector.normalized(normalization);
}

const SliceParameters& ReadSliceParameters() {
  SliceParameters* p = &slice_parameters;

  p->density = cv_reader.pot(POTS_ADC_CHANNEL_DENSITY);
  if (!normalization_detector.normalized(
      NORMALIZATION_DETECTOR_CHANNEL_DENSITY_CV)) {
    p->density += cv_reader.cv(CV_ADC_CHANNEL_DENSITY);
  }

  // TIME sets the length of the loop while the quality button is held.
  ui.ProcessTimePot(cv_reader.pot(POTS_ADC_CHANNEL_TIME));
  p->order = 2.0f * ui.time() - 1.0f;
  p->loop = ui.loop();
  p->size = 2.0f * cv_reader.pot(POTS_ADC_CHANNEL_SIZE) - 1.0f;
  p->shape = 2.0f * cv_reader.pot(POTS_ADC_CHANNEL_SHAPE) - 1.0f;
  p->breaks = 2.0f * cv_reader.pot(POTS_ADC_CHANNEL_PITCH) - 1.0f;

  ReadModulation(
      POTS_ADC_CHANNEL_TIME_AMOUNT,
      CV_ADC_CHANNEL_TIME,
      NORMALIZATION_DETECTOR_CHANNEL_TIME_CV,
      1.0f,
      &p->order_modulation);
  ReadModulation(
      POTS_ADC_CHANNEL_SIZE_AMOUNT,
      CV_ADC_CHANNEL_SIZE,
      NORMALIZATION_DETECTOR_CHANNEL_SIZE_CV,
      1.0f,
      &p->size_modulation);
  ReadModulation(
      POTS_ADC_CHANNEL_SHAPE_AMOUNT,
      CV_ADC_CHANNEL_SHAPE,
      NORMALIZATION_DETECTOR_CHANNEL_SHAPE_CV,
      1.0f,
      &p->shape_modulation);
  // The PITCH CV is calibrated in semitones: 5V covers one side of the knob.
  ReadModulation(
      POTS_ADC_CHANNEL_PITCH_AMOUNT,
      CV_ADC_CHANNEL_PITCH,
      NORMALIZATION_DETECTOR_CHANNEL_PITCH_CV,
      1.0f / 120.0f,
      &p->breaks_modulation);

  CONSTRAIN(p->density, 0.0f, 1.0f);
  return *p;
}

void Process(
    const Codec::Event* events,
    const Codec::Frame* in,
    Codec::Frame* out,
    size_t size) {
#ifdef LOAD_METER
  load_meter::Callback load_meter_callback;
#endif  // LOAD_METER
#ifdef DWT_CALIBRATION
  dwt_calibration::Callback calibration_callback;
#endif  // DWT_CALIBRATION
#ifdef PROFILE_INTERRUPT
  ScopedDebugPinToggler toggler;
#endif  // PROFILE_INTERRUPT
  FloatFrame float_in[kMaxCodecBlockSize];
  FloatFrame float_out[kMaxCodecBlockSize];
  bool freeze[kMaxCodecBlockSize];
  GateFlags seed[kMaxCodecBlockSize];


  // Normalization detection. Gates delayed before SEED was unpatched are
  // dropped, so a cable plugged in later starts no stale grain.
  if (normalization_detector.Process(
          events[size - 1],
          in[size - 1],
          cv_reader.cv_values())) {
    event_delay.Reset();
  }
  
  // CV Reading
  cv_reader.Read();
  for (int i = 0; i < Ui::MIX_PARAMETER_LAST; ++i) {
    ui.ProcessPot(
        Ui::MixParameter(i),
        cv_reader.pot(PotsAdcChannel(POTS_ADC_CHANNEL_FEEDBACK + i)));
  }
  
  // Conversion of events into the right format.
  bool freeze_block = false;
  for (size_t i = 0; i < size; ++i) {
    freeze[i] = ui.freeze_button_state() || (events[i] & Codec::EVENT_FREEZE);
    freeze_block |= freeze[i];
  }
  ui.set_freeze_led_state(freeze_block);
  
  GateFlags* seed_input = NULL;
  if (!normalization_detector.normalized(NORMALIZATION_DETECTOR_CHANNEL_SEED)) {
    for (size_t i = 0; i < size; ++i) {
      event_delay.Write(events[i]);
      // Delay the seed input by 2.5ms.
      Codec::Event delayed_event = event_delay.Read(size * 10);
      bool has_seed = delayed_event & Codec::EVENT_SEED;
      previous_seed = seed[i] = ExtractGateFlags(previous_seed, has_seed);
    }
    seed_input = seed;
  } else {
    previous_seed = GATE_FLAG_LOW;
  }
  ui.set_seed_led_state(processor.beat() && !codec_transition_frames);
  ui.set_overwrite_reserve(processor.overwrite_reserve());
  
  // Conversion of input samples into floats, with the gain set by hand.
  gain_control.Process(
      !codec_transition_frames,
      settings.state().gain,
      normalization_detector.normalized(
          NORMALIZATION_DETECTOR_CHANNEL_AUDIO_LEFT),
      normalization_detector.normalized(
          NORMALIZATION_DETECTOR_CHANNEL_AUDIO_RIGHT),
      in,
      float_in,
      size);
  if (codec_transition_frames) {
    --codec_transition_frames;
    Codec::Frame silence;
    silence.l = 0;
    silence.r = 0;
    fill(&out[0], &out[size], silence);
    return;
  }
  
  const SliceParameters& p = ReadSliceParameters();

  float mix_parameter[Ui::MIX_PARAMETER_LAST];
  for (int i = 0; i < Ui::MIX_PARAMETER_LAST; ++i) {
    float base = ui.mix_parameter(Ui::MixParameter(i)) * 1.005f;
    float amount = settings.state().assignable_cv_destination == 3
        ? float(settings.state().assignable_cv_amount[i]) / 256.0f
        : (settings.state().assignable_cv_destination == i ? 1.0f : 0.0f);
    mix_parameter[i] = base + \
        (cv_reader.cv(CV_ADC_CHANNEL_ASSIGN) - 0.002f) * amount;
    CONSTRAIN(mix_parameter[i], 0.0f, 1.0f);
  }

  Processor::MixParameters m;
  m.feedback = mix_parameter[Ui::MIX_PARAMETER_FEEDBACK];
  m.dry_wet = mix_parameter[Ui::MIX_PARAMETER_DRY_WET];
  m.reverb_amount = mix_parameter[Ui::MIX_PARAMETER_REVERB];
  m.output_gate = settings.state().gate_output_mode;

  SeedButtonState seed_button_state = ui.seed_button_locked()
      ? SEED_BUTTON_STATE_LOCKED
      : (ui.seed_button_state() ? SEED_BUTTON_STATE_ON : SEED_BUTTON_STATE_OFF);
  
  if (ui.trim_flag()) {
    processor.Trim();
    ui.ClearTrimFlag();
  }
#ifdef DWT_CALIBRATION
  if (dwt_calibration::stats.synthetic) {
    dwt_calibration::PrepareSynthetic(
        processor, delay_buffer_1, sizeof(delay_buffer_1),
        delay_buffer_2, sizeof(delay_buffer_2), reverb_buffer,
        slice_parameters, m, seed_button_state, seed_input, seed,
        freeze, float_in, size, calibration_callback);
  }
#endif  // DWT_CALIBRATION
  // Fade out while main waits to restart the codec.
  codec_fade_previous_gain = codec_fade_gain;
  if (codec_fade) {
    codec_fade_gain = max(0.0f, codec_fade_gain - kCodecFadeStep);
    if (codec_fade_previous_gain == 0.0f) {
      Codec::Frame silence;
      silence.l = 0;
      silence.r = 0;
      fill(&out[0], &out[size], silence);
      return;
    }
  } else if (codec_fade_gain < 1.0f) {
    codec_fade_gain = min(1.0f, codec_fade_gain + kCodecFadeStep);
  }
#ifdef DWT_CALIBRATION
  const uint32_t calibration_start = dwt_calibration::Read();
#endif  // DWT_CALIBRATION
  processor.Process(
      seed_button_state,
      seed_input,
      freeze,
      p, m,
      float_in,
      float_out, size);
#ifdef DWT_CALIBRATION
  dwt_calibration::Record(1, dwt_calibration::Read() - calibration_start);
#endif  // DWT_CALIBRATION
  
  if (codec_fade_previous_gain != 1.0f || codec_fade_gain != 1.0f) {
    ParameterInterpolator gain(
        &codec_fade_previous_gain, codec_fade_gain, size);
    for (size_t i = 0; i < size; ++i) {
      float_out[i] = float_out[i] * gain.Next();
    }
  }

  // Conversion of output samples into integers.
  for (size_t i = 0; i < size; ++i) {
    float l = float_out[i].l;
    float r = float_out[i].r;
    CONSTRAIN(l, -1.0f, 0.999999f);
    CONSTRAIN(r, -1.0f, 0.999999f);
    out[i].l = static_cast<int32_t>(l * 2147483648.0f);
    out[i].r = static_cast<int32_t>(r * 2147483648.0f);
  }
}

void StartCodec(int sr, Codec::FillBufferCallback callback) {
  const bool started = codec_sample_rate || codec_retry_sample_rate
      ? codec.Restart(codec_sample_rate, sr, sr / kBlockRate, callback)
      : codec.Start(sr, sr / kBlockRate, callback);
  codec_sample_rate = started ? sr : 0;
  codec_retry_sample_rate = started ? 0 : sr;
  if (!started) {
    codec_retry_callback = callback;
    codec_retry_time = system_clock.milliseconds();
  }
}

void ConfigureAndStartCodec() {
  int sr = int(processor.sample_rate());

  gain_control.Init(
      float(sr),
      processor.media() == Processor::MEDIA_DIRTY_TAPE ||
          processor.media() == Processor::MEDIA_CLEAN_TAPE);
  normalization_detector.Init(sr == 48000 ? 2 : (sr == 32000 ? 3 : 4));
  event_delay.Init();

  codec_transition_frames = kBlockRate / 4;
  codec_fade = false;
  if (sr == codec_sample_rate) {
    // Same clocks: the converter played silence while paused.
    codec.Resume(&Process);
    return;
  }
  StartCodec(sr, &Process);
}

void Init() {
  System sys;
  sys.Init(true);

  Watchdog::Start();
  freeze_input.Init();
  seed_input.Init();
  codec.Init();

#ifdef LOAD_METER
  load_meter::Init();
#endif  // LOAD_METER
#ifdef DWT_CALIBRATION
  dwt_calibration::Init();
#endif  // DWT_CALIBRATION
  codec_sample_rate = 0;
  codec_retry_sample_rate = 0;
  codec_fade = false;
  codec_fade_gain = 1.0f;
  codec_fade_previous_gain = 1.0f;

  cv_reader.Init(&settings);
  calibrator.Init(&settings, &cv_reader, &normalization_detector);
  
  uint8_t* delay_buffers[3];
  delay_buffers[0] = delay_buffer_1;
  delay_buffers[1] = delay_buffer_1 + (256 * 1024);
  delay_buffers[2] = delay_buffer_2;
  
  processor.Init(delay_buffers, reverb_buffer);
  background_buffer_backup.Init(&processor, &settings);

  ui.Init(&settings, &gain_control, &calibrator, &background_buffer_backup);
  
  factory_test.Init(
      &cv_reader,
      &normalization_detector,
      &calibrator,
      &ui.switches());
  
  gain_control.Init(48000.0f, false);

  const bool recovery_mode = ui.pressed_immediate(SWITCH_SEED);
  boot_stage = BOOT_STAGE_SETTINGS;
  const bool freshly_baked = !settings.Init(recovery_mode);
  if (settings.repair() != STORAGE_REPAIR_NONE) {
    boot_stage = BOOT_STAGE_FROZEN_BUFFER;
    background_buffer_backup.EraseDamagedSectors();
  }
  if (freshly_baked && !skip_factory_test) {
    factory_test.Start();
    ui.set_factory_test(true);
    normalization_detector.Init(2);
    StartCodec(48000, &FactoryTest::ProcessFn);
  } else {
#ifdef PROFILE_INTERRUPT
    DebugPin::Init();
#endif  // PROFILE_INTERRUPT
    ui.set_factory_test(false);
    ui.ShowStorageStatus();
  }
  ready = true;
  
  boot_stage = BOOT_STAGE_FROZEN_BUFFER;
  bool was_frozen = background_buffer_backup.Load();
  if (was_frozen) {
    ui.set_freeze_button_state(was_frozen);
    ConfigureAndStartCodec();
  }
  boot_stage = BOOT_STAGE_RUNNING;
}

// Codec restarts fade the output out first: true once it is silent.
bool FadedOut() {
  // Before the first start there is no audio to fade.
  codec_fade = codec_sample_rate != 0;
  return !codec_sample_rate || codec_fade_gain == 0.0f;
}

void MonitorStateChange() {
  if (codec_retry_sample_rate) {
    if (system_clock.milliseconds() - codec_retry_time >= 100) {
      StartCodec(codec_retry_sample_rate, codec_retry_callback);
    }
    return;
  }
  if (ui.should_ignore_state_change() || codec_transition_frames) {
    codec_fade = false;
    return;
  }
  // FREEZE pressed or gated since the last block holds a handoff before it
  // shows; the first codec start is no handoff (#432, #467).
  if (codec_sample_rate &&
      (ui.freeze_button_state() || freeze_input.Read())) {
    codec_fade = false;
    return;
  }
  
  // Awful block of code to troubleshoot glitches related to changes of
  // sample rate and more general codec settings.
  //
  // static uint32_t elapsed = 0;
  // bool autoreset = (system_clock.milliseconds() - elapsed) >= 400;
  // if (autoreset) {
  //   settings.mutable_state()->media = 
  //       (settings.mutable_state()->media + 1) % 4;
  // }

  Processor::Media media = Processor::Media(settings.state().media);
  // With nothing patched there is no layout to detect: keep the current one,
  // and the recording made with it.
  bool mono = normalization_detector.no_input()
      ? processor.mono()
      : normalization_detector.mono();
  bool media_changed = media != processor.media();
  bool mono_changed = mono != processor.mono();
  // The codec isn't started by Init, except on a restored recording.
  bool first_start = codec_sample_rate == 0;
  
  if (first_start || mono_changed || media_changed) {
    if (!FadedOut()) {
      return;
    }
    // elapsed = system_clock.milliseconds();
    codec.Pause();
    processor.Configure(media, mono);
    ConfigureAndStartCodec();
  }
  // Restarted, or nothing to restart after all: fade back in.
  codec_fade = false;
}

int main(void) {
  Init();

  while (1) {
    ui.DoEvents();
    factory_test.DoEvents();
    MonitorStateChange();
    background_buffer_backup.Process(ui.freeze_led_state());
    processor.WasteCPUCycles(16);
  }
}

