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
// Granular processor.

#ifndef BEADS_DSP_GRANULAR_PROCESSOR_H_
#define BEADS_DSP_GRANULAR_PROCESSOR_H_

#include "stmlib/stmlib.h"
#include "stmlib/dsp/filter.h"
#include "stmlib/dsp/parameter_interpolator.h"
#include "stmlib/dsp/sample_rate_converter.h"

#include "beads/dsp/delay_granular_player.h"
#include "beads/dsp/limiter.h"
#include "beads/dsp/slicer.h"
#include "beads/dsp/sample_rate_conversion_filters.h"

namespace beads {

template<Resolution resolution, int max_delay, int ratio>
class GranularProcessor {
 public:
  GranularProcessor() { }
  ~GranularProcessor() { }
  
  inline void Init(
      float sample_rate,
      uint8_t* buffers[]) {
    mono_delay_line_.Init(buffers);
    stereo_delay_line_.Init(buffers);

    dummy_granular_player_.Init(sample_rate);
    
    feedback_ = 0.0f;
    previous_sample_ = 0.0f;
    
    for (size_t i = 0; i < 2; ++i) {
      dc_blocker_[i].Init();
      dc_blocker_[i].template set_f_q<stmlib::FREQUENCY_FAST>(
          40.0f / sample_rate, 0.5f);

      src_down_[i].Init();
      src_up_[i].Init();
    }
    
    input_limiter_.Init(1.0f / sample_rate, 0.95f);
  }
  
  inline void Reset() {
    mono_delay_line_.Reset();
    stereo_delay_line_.Reset();
  }
  
  inline int max_delay_times_ratio() const {
    return max_delay * ratio;
  }
  
  inline void Trim(bool mono) {
    if (mono) {
      mono_delay_line_.Trim();
    } else {
      stereo_delay_line_.Trim();
    }
  }
  
  inline void RebuildDelayTail(bool mono) {
    if (mono) {
      mono_delay_line_.RebuildTail();
    } else {
      stereo_delay_line_.RebuildTail();
    }
  }

  inline int* mutable_delay_write_ptr(bool mono) {
    return mono
        ? mono_delay_line_.mutable_write_ptr()
        : stereo_delay_line_.mutable_write_ptr();
  }
  
  inline int remaining(bool mono) const {
    return mono
        ? mono_delay_line_.remaining()
        : stereo_delay_line_.remaining();
  }
  
  inline uint8_t* delay_buffer_raw_bytes(bool mono, size_t offset) {
    // Independently of the stereo/mono setting, we're writing in the same
    // bytes anyway!
    return mono_delay_line_.raw_bytes(offset);
  }
  
  inline void WasteCPUCycles(size_t size) {
    Parameters p;
  
    p.time.base = 0.0f;
    p.time.attenuverter = 1.0f;
    p.time.has_cv = false;

    p.size.base = 0.0f;
    p.size.attenuverter = 1.0f;
    p.size.has_cv = false;

    p.shape.base = 0.0f;
    p.shape.attenuverter = 1.0f;
    p.shape.has_cv = false;

    p.pitch.base = 0.0f;
    p.pitch.attenuverter = 1.0f;
    p.pitch.has_cv = false;
    
    p.monophonic_mode = false;

    FloatFrame out;
    out.l = 0.0f;
    out.r = 0.0f;
    
    for (size_t i = 0; i < size; ++i) {
      TriggerGenerator::Output trigger = { };
      trigger.trigger = i == 0;
      trigger.fractional_sample = 0.0f;
      trigger.regularity = 1.0f;
      
      dummy_granular_player_.Render(&stereo_delay_line_, trigger, p, &out);
    }
  }
  
  // clock and tap hold a true value for the samples on which a clock pulse, or
  // a press on the SEED button, occurs.
  inline void Process(
      Slicer* slicer,
      const SliceParameters& parameters,
      bool external_clock,
      const bool* pulse,
      const bool* tap,
      const bool* freeze,
      const float feedback,
      const bool mono,
      const FloatFrame* in,
      FloatFrame* out,
      bool* gate,
      size_t size) {
    if (ratio == 1) {
      ProcessInternal(
          slicer, parameters, external_clock, pulse, tap, freeze, feedback,
          mono, in, out, gate, size);
    } else {
      size_t d_size = size / size_t(ratio);

      bool d_pulse[d_size];
      bool d_tap[d_size];
      bool d_freeze[d_size];
      bool d_gate[d_size];
      FloatFrame d_in[d_size];
      FloatFrame d_out[d_size];
      float downsampled[d_size];
      float upsampled[size];

      DownsampleGate(pulse, d_pulse, size);
      DownsampleGate(tap, d_tap, size);
      DownsampleGate(freeze, d_freeze, size);
      
      for (size_t channel = 0; channel < 2; ++channel) {
        for (size_t i = 0; i < size; ++i) {
          upsampled[i] = *(&(in[i].l) + channel);
        }
        src_down_[channel].Process(upsampled, downsampled, size);
        for (size_t i = 0; i < d_size; ++i) {
          *(&(d_in[i].l) + channel) = downsampled[i];
        }
      }

      ProcessInternal(
          slicer, parameters, external_clock, d_pulse, d_tap, d_freeze,
          feedback, mono, d_in, d_out, d_gate, d_size);
      
      for (size_t channel = 0; channel < 2; ++channel) {
        for (size_t i = 0; i < d_size; ++i) {
          downsampled[i] = *(&(d_out[i].l) + channel);
        }
        src_up_[channel].Process(downsampled, upsampled, d_size);
        for (size_t i = 0; i < size; ++i) {
          *(&(out[i].l) + channel) = upsampled[i];
        }
      }
      for (size_t i = 0; i < size; ++i) {
        gate[i] = d_gate[i / size_t(ratio)];
      }
    }
  }
  
 private:
  inline void DownsampleGate(const bool* in, bool* out, size_t size) {
    for (size_t i = 0; i < size / ratio; ++i) {
      bool output = false;
      for (size_t j = 0; j < ratio; ++j) {
        output |= *in;
        ++in;
      }
      *out = output;
      ++out;
    }
  }
  
  inline void ProcessInternal(
      Slicer* slicer,
      const SliceParameters& parameters,
      bool external_clock,
      const bool* pulse,
      const bool* tap,
      const bool* freeze,
      const float feedback,
      const bool mono,
      const FloatFrame* in,
      FloatFrame* out,
      bool* gate,
      size_t size) {
    if (mono) {
      ProcessInternal(
          &mono_delay_line_, slicer, parameters, external_clock, pulse, tap,
          freeze, feedback, in, out, gate, size);
    } else {
      ProcessInternal(
          &stereo_delay_line_, slicer, parameters, external_clock, pulse, tap,
          freeze, feedback, in, out, gate, size);
    }
  }

  template<typename DelayLineType>
  inline void ProcessInternal(
      DelayLineType* delay_line,
      Slicer* slicer,
      const SliceParameters& parameters,
      bool external_clock,
      const bool* pulse,
      const bool* tap,
      const bool* freeze,
      const float feedback,
      const FloatFrame* in,
      FloatFrame* out,
      bool* gate,
      size_t size) {
    stmlib::ParameterInterpolator feedback_modulation(
        &feedback_, feedback, size);
    
    const float max_feedback_gain = 1.5f;

    const float lp_coefficients[RESOLUTION_LAST] = { 0.75f, 0.9f, 0.999f };
    const float soft_limit_gains[RESOLUTION_LAST] = { 1.75f, 1.3f, 0.0f };

    const float lp_coefficient = lp_coefficients[resolution];
    const float soft_limit_gain = soft_limit_gains[resolution];
    
    while (size--) {
      const float feedback = feedback_modulation.Next();
      FloatFrame input = *in;
      FloatFrame s = input;
      
      if (soft_limit_gain) {
        const float gain = max_feedback_gain / soft_limit_gain;
        s += previous_sample_ * feedback * gain;
      } else {
        s += previous_sample_ * feedback * feedback * max_feedback_gain;
      }
      input_limiter_.Process(&s, 1);

      if (soft_limit_gain) {
        s *= soft_limit_gain;
        s.l = stmlib::SoftClip(s.l);
        s.r = stmlib::SoftClip(s.r);
        s = input + feedback * (s - input);
      }

      out->l = 0.0f;
      out->r = 0.0f;
      const bool frozen = *freeze || slicer->recording_paused();
      delay_line->Write(s, frozen);
      *gate = slicer->Render(
          delay_line, parameters, frozen, external_clock, *pulse, *tap, out);
      
      ONE_POLE(
          previous_sample_.l,
          dc_blocker_[0].template Process<stmlib::FILTER_MODE_HIGH_PASS>(
              out->l),
          lp_coefficient);
      ONE_POLE(
          previous_sample_.r,
          dc_blocker_[1].template Process<stmlib::FILTER_MODE_HIGH_PASS>(
              out->r),
          lp_coefficient);

      ++pulse;
      ++tap;
      ++freeze;
      ++in;
      ++out;
      ++gate;
    }
  }
      
  DelayGranularPlayer dummy_granular_player_;
  
  DelayLine<resolution, max_delay, 2> stereo_delay_line_;
  DelayLine<resolution, max_delay * 2, 1> mono_delay_line_;
  
  stmlib::SampleRateConverter<stmlib::SRC_DOWN, ratio, 48> src_down_[2];
  stmlib::SampleRateConverter<stmlib::SRC_UP, ratio, 48> src_up_[2];
  
  float feedback_;
  FloatFrame previous_sample_;
  
  stmlib::Svf dc_blocker_[2];
  
  Limiter input_limiter_;
    
  DISALLOW_COPY_AND_ASSIGN(GranularProcessor);
};

}  // namespace beads

#endif  // BEADS_DSP_GRANULAR_PROCESSOR_H_
