// Copyright 2017 Emilie Gillet.
//
// Author: Emilie Gillet (emilie.o.gillet@gmail.com)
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
// The whole FX chain.

#include "beads/dsp/processor.h"

#include <algorithm>

#include "beads/dsp/mu_law.h"

namespace beads {

using namespace std;
using namespace stmlib;

void Processor::Init(
    uint8_t* buffers[],
    uint16_t* reverb_buffer) {
  processor_digital_.Init(48000.0f, buffers);
  processor_vintage_digital_.Init(32000.0f, buffers);
  processor_clean_tape_.Init(24000.0f, buffers);
  processor_dirty_tape_.Init(24000.0f, buffers);
  
  dry_ = 0.0f;
  wet_ = 0.0f;
  
  reverb_.Init(reverb_buffer, 48000.0f);
#ifdef ENABLE_HARDWARE_24K
  wow_and_flutter_.Init(24000.0f);
  wow_and_flutter_.set_lp(0.95f);
#else
  wow_and_flutter_.Init(48000.0f);
  wow_and_flutter_.set_lp(0.6f);
#endif  // ENABLE_HARDWARE_24K

  Configure(MEDIA_DIGITAL, false);
}

void Processor::Configure(Media media, bool mono) {
  media_ = media;
  mono_ = mono;
  
  int max_delay = 0;

  switch (media_) {
    case MEDIA_DIGITAL:
      processor_digital_.Reset();
      max_delay = processor_digital_.max_delay_times_ratio();
      break;
    case MEDIA_VINTAGE_DIGITAL:
      processor_vintage_digital_.Reset();
      max_delay = processor_vintage_digital_.max_delay_times_ratio();
      break;
    case MEDIA_CLEAN_TAPE:
      processor_clean_tape_.Reset();
      max_delay = processor_clean_tape_.max_delay_times_ratio();
      break;
    case MEDIA_DIRTY_TAPE:
      processor_dirty_tape_.Reset();
      max_delay = processor_dirty_tape_.max_delay_times_ratio();
      break;
  }
  
  float sr = sample_rate();
  pre_reverb_limiter_.Init(1.0f / (sr * 4.0f), 0.9f);
  output_limiter_.Init(1.0f / (sr * 6.0f), 0.9f);
  const int channel_ratio = mono ? 2 : 1;
  slicer_.Init(sr / float(ratio()), max_delay * channel_ratio / ratio());
  echo_.Init(sr);
  previous_seed_button_state_ = SEED_BUTTON_STATE_LOCKED;
  reverb_.Reset(sr);
}

void Processor::Process(
    SeedButtonState seed_button_state,
    const stmlib::GateFlags* seed_input,
    const bool* freeze,
    const SliceParameters& parameters,
    const MixParameters& mix_parameters,
    const FloatFrame* in,
    FloatFrame* out,
    size_t size) {
  const bool external_clock = seed_input != NULL;
  bool gate_out[size];
  bool pulse[size];
  bool tap[size];
  for (size_t i = 0; i < size; ++i) {
    pulse[i] = external_clock && (seed_input[i] & GATE_FLAG_RISING);
    tap[i] = false;
  }
  
  // The SEED button taps the tempo if there is no clock to follow, or mutates
  // the pattern. A long press restores it.
  if (seed_button_state != previous_seed_button_state_) {
    if (seed_button_state == SEED_BUTTON_STATE_ON) {
      if (external_clock) {
        slicer_.Mutate();
      } else {
        tap[0] = true;
      }
    } else if (seed_button_state == SEED_BUTTON_STATE_LOCKED) {
      slicer_.Restore();
    }
    previous_seed_button_state_ = seed_button_state;
  }
  
  FloatFrame dry_signal[size];
  
  // Slicing.
  const float feedback = mix_parameters.feedback;
  switch (media_) {
    case MEDIA_DIGITAL:
      processor_digital_.Process(
          &slicer_, parameters, external_clock, pulse, tap, freeze, feedback,
          mono_, in, out, gate_out, size);
      copy(&in[0], &in[size], &dry_signal[0]);
      break;
    
    case MEDIA_VINTAGE_DIGITAL:
      processor_vintage_digital_.Process(
          &slicer_, parameters, external_clock, pulse, tap, freeze, feedback,
          mono_, in, out, gate_out, size);
      for (size_t i = 0; i < size; ++i) {
        dry_signal[i].l = static_cast<int32_t>(in[i].l * 4096.0f) / 4096.0f;
        dry_signal[i].r = static_cast<int32_t>(in[i].r * 4096.0f) / 4096.0f;
      }
      break;
    
    case MEDIA_CLEAN_TAPE:
      processor_clean_tape_.Process(
          &slicer_, parameters, external_clock, pulse, tap, freeze, feedback,
          mono_, in, out, gate_out, size);
      copy(&in[0], &in[size], &dry_signal[0]);
      break;
    
    case MEDIA_DIRTY_TAPE:
      processor_dirty_tape_.Process(
          &slicer_, parameters, external_clock, pulse, tap, freeze, feedback,
          mono_, in, out, gate_out, size);
      for (size_t i = 0; i < size; ++i) {
        dry_signal[i].l = MuLaw2Lin(
            Lin2MuLaw(
                stmlib::Clip16(static_cast<int32_t>(in[i].l * 32768.0f))));
        dry_signal[i].r = MuLaw2Lin(
            Lin2MuLaw(
                stmlib::Clip16(static_cast<int32_t>(in[i].r * 32768.0f))));
      }
      break;
  }
  
  // The same knob brings the delay, then the feedback of the slicer.
  echo_.set_time(slicer_.echo_steps(), slicer_.step_duration());
  echo_.Process(feedback, out, size);

  // Wow and flutter simulation. The dry signal stays in time and in tune.
  if (media_ == MEDIA_DIRTY_TAPE) {
    wow_and_flutter_.Process(out, size);
  }

  // Dry/wet balance.
  const float post_gain_dry = 0.75f;
  const float post_gain_wet = 0.75f;
  const float dry_wet = mix_parameters.dry_wet;
  const float dry = (1.0f - dry_wet) * (1.0f + dry_wet) * post_gain_dry;
  const float wet = dry_wet * (2.0f - dry_wet) * post_gain_wet;

  stmlib::ParameterInterpolator dry_modulation(&dry_, dry, size);
  stmlib::ParameterInterpolator wet_modulation(&wet_, wet, size);

  for (size_t i = 0; i < size; ++i) {
    out[i] = dry_modulation.Next() * dry_signal[i] + \
        wet_modulation.Next() * out[i];
  }
  
  pre_reverb_limiter_.Process(out, size);
  
  // Reverb.
  const bool caveman = media_ != MEDIA_DIGITAL;
  const float reverb = mix_parameters.reverb_amount;
  const float reverb_mix = reverb * reverb * 0.9f;
  const float reverb_time = reverb * reverb * reverb;
  reverb_.set_mix(reverb_mix);
  reverb_.set_time(caveman
      ? (0.45f + 0.5f * reverb_time)
      : (0.3f + 0.6f * reverb_time));
  reverb_.set_lp(
      caveman ? 0.4f : (media_ == MEDIA_VINTAGE_DIGITAL ? 0.75f : 0.6f));
  reverb_.Process(out, size);
  
  // Final clipping/limiting
  output_limiter_.Process(out, size);
  
  if (mix_parameters.output_gate) {
    for (size_t i = 0; i < size; ++i) {
      out[i].l = (out[i].l + out[i].r) * 0.5f;
      out[i].r = gate_out[i] ? -0.8f : 0.0f;
    }
  }
}

}  // namespace beads