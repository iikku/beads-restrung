// Copyright 2018 Emilie Gillet.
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
//
// -----------------------------------------------------------------------------
//
// User interface

#include "beads/ui.h"

#include "beads/load_meter.h"

#include <algorithm>

#include "stmlib/system/system_clock.h"

#include "beads/background_buffer_backup.h"
#include "beads/calibrator.h"
#include "beads/gain_control.h"
#include "beads/settings.h"

namespace beads {

using namespace std;
using namespace stmlib;

const uint32_t kStorageStatusTime = 3000;

// Holding the quality button longer than this does not change the quality.
const uint32_t kQualityPressTime = 1500;

const int kNumLoops = 7;

/* static */
const uint32_t Ui::long_press_duration[SWITCH_LAST] = {
  4000, 1000, 0x7fffffff, 0x7fffffff
};

void Ui::Init(
    Settings* settings,
    GainControl* gain_control,
    Calibrator* calibrator,
    BackgroundBufferBackup* background_buffer_backup) {
  leds_.Init();
  switches_.Init();
  
  system_clock.Init();
  
  settings_ = settings;
  gain_control_ = gain_control;
  calibrator_ = calibrator;
  background_buffer_backup_ = background_buffer_backup;
  
  mode_ = MODE_NORMAL;
  storage_status_time_ = 0;
  
  queue_.Init();
  
  fill(&press_time_[0], &press_time_[SWITCH_LAST], 0);
  fill(&ignore_release_[0], &ignore_release_[SWITCH_LAST], false);
  fill(&suppressed_press_[0], &suppressed_press_[SWITCH_LAST], false);
  
  freeze_button_state_ = false;
  freeze_led_state_ = false;
  
  seed_button_state_ = false;
  seed_button_locked_ = true;
  seed_led_state_ = false;
  trim_flag_ = false;
  
  overwrite_reserve_ = 1.0f;
  
  for (int i = 0; i < MIX_PARAMETER_LAST; ++i) {
    assignable_cv_pot_[i].Init(1.0f, 0.0f);
  }
  time_pot_.Init(1.0f, 0.0f);
  // 16 bars, or rather the longest loop which fits at this tempo and quality.
  loop_index_ = kNumLoops - 1;
}

void Ui::ShowStorageStatus() {
  switch (settings_->repair()) {
    case STORAGE_REPAIR_CALIBRATION_RESET:
      mode_ = MODE_REPAIR_CALIBRATION_RESET;
      break;
    case STORAGE_REPAIR_FAILED:
      mode_ = MODE_REPAIR_FAILED;
      break;
    default:
      if (!settings_->write_locked()) {
        return;
      }
      mode_ = MODE_STORAGE_WARNING;
      break;
  }
  storage_status_time_ = system_clock.milliseconds();
}

void Ui::Poll() {
  system_clock.Tick();
  switches_.Debounce();
  
  // Ignore buttons held through the storage status shown at power-up.
  const bool accept_switch_events = !showing_storage_status();
  for (int i = 0; i < SWITCH_LAST; ++i) {
    Switch s = Switch(i);
    
    if (!accept_switch_events && !switches_.up(s)) {
      suppressed_press_[i] = true;
    } else if (switches_.released(s) || switches_.up(s)) {
      suppressed_press_[i] = false;
    }

    if (switches_.just_pressed(s)) {
      ignore_release_[i] = !accept_switch_events || suppressed_press_[i];
      if (!ignore_release_[i]) {
        queue_.AddEvent(CONTROL_SWITCH, i, 0);
      }
      press_time_[i] = system_clock.milliseconds();
    }
    
    if (switches_.pressed(s) && !ignore_release_[i]) {
      uint32_t pressed_time = system_clock.milliseconds() - press_time_[i];
      if (pressed_time >= long_press_duration[i]) {
        if (accept_switch_events) {
          queue_.AddEvent(CONTROL_SWITCH, i, pressed_time);
        }
        ignore_release_[i] = true;
      }
    }
    
    if (switches_.released(s) && !ignore_release_[i]) {
      if (accept_switch_events) {
        queue_.AddEvent(
            CONTROL_SWITCH,
            i,
            system_clock.milliseconds() - press_time_[i] + 1);
      }
      ignore_release_[i] = true;
    }
  }
  
  for (int i = 0; i < MIX_PARAMETER_LAST; ++i) {
    PotController* p = &assignable_cv_pot_[i];
    p->ProcessUIRate();
    if (p->editing_hidden_parameter()) {
      State* state = settings_->mutable_state();
      if (chord_modifier(SWITCH_ASSIGN)) {
        state->assignable_cv_destination = 3;
        state->assignable_cv_amount[i] = p->hidden_parameter() * 256.0f;
      } else if (i == MIX_PARAMETER_FEEDBACK && adjusting_gain()) {
        // Reaches both ends of the range.
        float gain = p->hidden_parameter() * 1.02f - 0.01f;
        CONSTRAIN(gain, 0.0f, 1.0f);
        state->gain = uint8_t(gain * 255.0f);
      }
    }
  }
  
  time_pot_.ProcessUIRate();
  if (time_pot_.editing_hidden_parameter() && chord_modifier(SWITCH_MEDIA)) {
    const float index = time_pot_.hidden_parameter() * float(kNumLoops);
    const float hysteresis = 0.1f;
    if (index < float(loop_index_) - hysteresis ||
        index > float(loop_index_ + 1) + hysteresis) {
      loop_index_ = int(index);
      CONSTRAIN(loop_index_, 0, kNumLoops - 1);
    }
  }

  UpdateLeds();
}

/* static */
const Leds::Color Ui::media_palette_[4] = {
  { 128, 0, 48 },
  { 255, 144, 0 },
  { 0, 255, 192 },
  { 192, 192, 208 },
};

void Ui::UpdateLeds() {
  leds_.Clear();
  
  int triangle = (system_clock.milliseconds() & 2047) >> 2;
  triangle = triangle >= 256 ? 511 - triangle : triangle;

  switch (mode_) {
    case MODE_PANIC:
    case MODE_STORAGE_WARNING:
      {
        bool blink = system_clock.milliseconds() & 64;
        for (int i = 0; i < LED_LAST; ++i) {
          leds_.set(Led(i), blink ? 255 : 0);
        }
      }
      break;
      
    case MODE_CALIBRATION_1:
    case MODE_CALIBRATION_2:
    case MODE_CALIBRATION_3:
    case MODE_CALIBRATION_4:
      {
        int channel = (int(mode_) - MODE_CALIBRATION_1) >> 1;
        int step = (int(mode_) - MODE_CALIBRATION_1) & 1;
        leds_.set(channel == 0 ? LED_FREEZE : LED_SEED, 255);
        leds_.set(LED_MEDIA_R, step == 1 ? 255 : 0);
        leds_.set(LED_MEDIA_G, step == 1 ? 255 : 255);
        leds_.set(LED_MEDIA_B, 0);
        leds_.set(LED_ASSIGN_1, triangle >> 2);
        leds_.set(LED_ASSIGN_2, triangle >> 2);
        leds_.set(LED_ASSIGN_3, triangle >> 2);
      }
      break;
    case MODE_DISPLAY_AUTOSAVE:
    case MODE_NORMAL:
      {
        const State& state = settings_->state();
        
        Leds::Color media_color = media_palette_[state.media];
        const float brightness = overwrite_reserve_ * \
            (state.monophonic_mode ? 0.5f : 1.0f);
        if (adjusting_gain()) {
          leds_.set_meter(0.05f + 0.95f * float(state.gain) / 256.0f);
        } else {
          leds_.set_media(media_color, brightness);
        }
        
        if (mode_ == MODE_DISPLAY_AUTOSAVE) {
          leds_.set(LED_FREEZE, state.disable_autosave ? 16 : 64);
        } else if (freeze_led_state_) {
          const bool saving = state.disable_autosave
              ? background_buffer_backup_->busy()
              : background_buffer_backup_->saving();
          leds_.set(LED_FREEZE, saving ? 128 : 255);
        } else {
          leds_.set(LED_FREEZE, 0);
        }
        
        leds_.set(LED_SEED, (seed_button_state_ || seed_led_state_) ? 255 : 0);
        
        if (time_pot_.editing_hidden_parameter()) {
          // Length of the loop: each LED is worth two settings.
          for (int i = 0; i < MIX_PARAMETER_LAST; ++i) {
            const int level = loop_index_ - 2 * i;
            leds_.set(
                Led(LED_ASSIGN_1 + i), level >= 2 ? 255 : (level == 1 ? 32 : 0));
          }
        } else if (state.assignable_cv_destination == 3) {
          for (int i = 0; i < MIX_PARAMETER_LAST; ++i) {
            leds_.set(
                Led(LED_ASSIGN_1 + i),
                state.assignable_cv_amount[i] >> 1);
          }
        } else {
          leds_.set(Led(LED_ASSIGN_1 + state.assignable_cv_destination), 128);
        }
#ifdef LOAD_METER
        // From left to right: above 50%, 70% and 85%. Red: a missed deadline.
        if (!time_pot_.editing_hidden_parameter()) {
          const uint32_t load = load_meter::percentage();
          leds_.set(LED_ASSIGN_1, load >= 50 ? 255 : 0);
          leds_.set(LED_ASSIGN_2, load >= 70 ? 255 : 0);
          leds_.set(LED_ASSIGN_3, load >= 85 ? 255 : 0);
          Leds::Color color;
          color.r = load_meter::missed() ? 255 : 0;
          color.g = load_meter::missed() ? 0 : 64;
          color.b = 0;
          leds_.set_media(color);
        }
#endif  // LOAD_METER
      }
      break;
      
    case MODE_FACTORY_TEST:
      for (int i = 0; i < LED_LAST; ++i) {
        leds_.set(Led(i), triangle);
      }
      break;

    case MODE_REPAIR_CALIBRATION_RESET:
    case MODE_REPAIR_FAILED:
      {
        // Repaired: slow green blink, ASSIGN LEDs lit. Failed: fast red
        // blink, ASSIGN LEDs blinking.
        const uint32_t elapsed = system_clock.milliseconds() - \
            storage_status_time_;
        const bool blink = (elapsed % 1000) < 500;
        const bool fast_blink = (elapsed % 250) < 125;
        Leds::Color color;
        color.r = 0;
        color.g = 0;
        color.b = 0;
        if (mode_ == MODE_REPAIR_FAILED) {
          color.r = fast_blink ? 255 : 0;
          for (int i = 0; i < MIX_PARAMETER_LAST; ++i) {
            leds_.set(Led(LED_ASSIGN_1 + i), fast_blink ? 255 : 0);
          }
        } else {
          color.g = blink ? 255 : 0;
          for (int i = 0; i < MIX_PARAMETER_LAST; ++i) {
            leds_.set(Led(LED_ASSIGN_1 + i), 255);
          }
        }
        leds_.set_media(color);
      }
      break;
  }
  
  if (mode_ != MODE_FACTORY_TEST && !showing_storage_status()) {
    leds_.set(LED_VU_METER, gain_control_->vu_meter());
  }
  leds_.Write();
}

void Ui::FlushEvents() {
  queue_.Flush();
}

void Ui::OnSwitchPressed(const Event& e) {
  // Combo
  //
  // SEED + FREEZE = restore the base pattern, as a long press on SEED.
  //
  if (chord_modifier(SWITCH_SEED) && e.control_id == SWITCH_FREEZE) {
    seed_button_locked_ = true;
    seed_button_state_ = false;
    ignore_release_[SWITCH_SEED] = ignore_release_[SWITCH_FREEZE] = true;
    return;
  }
  
  // Combo
  //
  // Assign + SEED = toggle gate output mode.
  //
  if (chord_modifier(SWITCH_ASSIGN) && e.control_id == SWITCH_SEED) {
    State* state = settings_->mutable_state();
    state->gate_output_mode = !state->gate_output_mode;
    settings_->SaveState();
    for (int i = 0; i < MIX_PARAMETER_LAST; ++i) {
      assignable_cv_pot_[i].Unlock();
    }
    ignore_release_[SWITCH_ASSIGN] = ignore_release_[SWITCH_SEED] = true;
    return;
  }

  // Combo
  //
  // Assign + FREEZE = toggle autosave.
  //
  if (chord_modifier(SWITCH_ASSIGN) && e.control_id == SWITCH_FREEZE) {
    State* state = settings_->mutable_state();
    state->disable_autosave = !state->disable_autosave;
    settings_->SaveState();
    for (int i = 0; i < MIX_PARAMETER_LAST; ++i) {
      assignable_cv_pot_[i].Unlock();
    }
    if (mode_ == MODE_CALIBRATION_1) {
      calibrator_->ResumeNormalization();
    }
    mode_ = MODE_DISPLAY_AUTOSAVE;
    ignore_release_[SWITCH_ASSIGN] = ignore_release_[SWITCH_FREEZE] = true;
    return;
  }

#ifdef ENABLE_ADVANCED_FEATURES
  // Combo
  //
  // Media + SEED = toogle monophonic mode.
  //
  if (chord_modifier(SWITCH_MEDIA) && e.control_id == SWITCH_SEED) {
    State* state = settings_->mutable_state();
    state->monophonic_mode = !state->monophonic_mode;
    settings_->SaveState();
    assignable_cv_pot_[0].Unlock();
    ignore_release_[SWITCH_MEDIA] = ignore_release_[SWITCH_SEED] = true;
    return;
  }

  // Combo
  //
  // Media + FREEZE = trim the buffer and unfreeze.
  //
  if (chord_modifier(SWITCH_MEDIA) && \
      e.control_id == SWITCH_FREEZE) {
    trim_flag_ = true;
    freeze_button_state_ = false;
    assignable_cv_pot_[0].Unlock();
    ignore_release_[SWITCH_MEDIA] = ignore_release_[SWITCH_FREEZE] = true;
    return;
  }
#endif  // ENABLE_ADVANCED_FEATURES
  
  // Combo
  //
  // Assign + Media = calibration mode.
  //
  if ((e.control_id == SWITCH_ASSIGN && chord_modifier(SWITCH_MEDIA)) || \
      (e.control_id == SWITCH_MEDIA && chord_modifier(SWITCH_ASSIGN))) {
    mode_ = MODE_CALIBRATION_1;
    calibrator_->Start();
    time_pot_.Unlock();
    for (int i = 0; i < MIX_PARAMETER_LAST; ++i) {
      assignable_cv_pot_[i].Unlock();
    }
    ignore_release_[SWITCH_MEDIA] = ignore_release_[SWITCH_ASSIGN] = true;
    return;
  }
  
  switch (e.control_id) {
    case SWITCH_FREEZE:
      freeze_button_state_ = !freeze_button_state_;
      break;

    case SWITCH_SEED:
      if (seed_button_locked_) {
        seed_button_locked_ = false;
      }
      seed_button_state_ = true;
      break;
      
    case SWITCH_MEDIA:
      time_pot_.Lock();
      assignable_cv_pot_[MIX_PARAMETER_FEEDBACK].Lock();
      break;

    case SWITCH_ASSIGN:
      for (int i = 0; i < MIX_PARAMETER_LAST; ++i) {
        assignable_cv_pot_[i].Lock();
      }
      break;
    
    default:
      break;
  }
}

void Ui::NextCalibrationStep() {
  switch (mode_) {
    case MODE_CALIBRATION_1:
      calibrator_->CalibrateOffsets();
      calibrator_->Calibrate(CV_ADC_CHANNEL_PITCH, 0, 12.0f);
      mode_ = MODE_CALIBRATION_2;
      break;

    case MODE_CALIBRATION_2:
      mode_ = calibrator_->Calibrate(CV_ADC_CHANNEL_PITCH, 1, 36.0f)
          ? MODE_CALIBRATION_3
          : MODE_PANIC;
      break;

    case MODE_CALIBRATION_3:
      calibrator_->Calibrate(CV_ADC_CHANNEL_DENSITY, 0, 0.2f);
      mode_ = MODE_CALIBRATION_4;
      break;
    
    case MODE_CALIBRATION_4:
      mode_ = calibrator_->Calibrate(CV_ADC_CHANNEL_DENSITY, 1, 0.6f)
          ? MODE_NORMAL
          : MODE_PANIC;
      // A calibration refused by the settings: the same rejection blink.
      if (mode_ == MODE_NORMAL && !calibrator_->Save()) {
        mode_ = MODE_PANIC;
        queue_.Touch();  // A full second of it after the save's erase.
      }
      break;
      
    default:
      break;
  }
}

void Ui::OnSwitchReleased(const Event& e) {
  switch (e.control_id) {
    case SWITCH_SEED:
      {
        if (uint32_t(e.data) >= long_press_duration[SWITCH_SEED]) {
          seed_button_locked_ = true;
        }
        seed_button_state_ = false;
      }
      break;

    case SWITCH_MEDIA:
      {
        PotController* gain_pot = &assignable_cv_pot_[MIX_PARAMETER_FEEDBACK];
        const bool gain_touched = gain_pot->editing_hidden_parameter();
        const bool pot_touched = gain_touched || \
            time_pot_.editing_hidden_parameter();
        time_pot_.Unlock();
        gain_pot->Unlock();
        if (gain_touched) {
          settings_->SaveState();
        }
        if (pot_touched) {
          break;
        }
        if (mode_ >= MODE_CALIBRATION_1 && mode_ <= MODE_CALIBRATION_4) {
          NextCalibrationStep();
        } else if (uint32_t(e.data) < kQualityPressTime) {
          // A long press does nothing.
          State* state = settings_->mutable_state();
          state->media = (state->media + 3) % 4;
          settings_->SaveState();
        }
      }
      break;

    case SWITCH_ASSIGN:
      {
        bool pot_touched = false;
        for (int i = 0; i < MIX_PARAMETER_LAST; ++i) {
          pot_touched = pot_touched || \
              assignable_cv_pot_[i].editing_hidden_parameter();
          assignable_cv_pot_[i].Unlock();
        }
        if (!pot_touched) {
          State* state = settings_->mutable_state();
          state->assignable_cv_destination = \
              state->assignable_cv_destination == 3
                  ? 0
                  : ((state->assignable_cv_destination + 1) % 3);
        }
        settings_->SaveState();
      }
      break;

    default:
      break;
  }
}

void Ui::DoEvents() {
  while (queue_.available()) {
    Event e = queue_.PullEvent();
    if (e.control_type == CONTROL_SWITCH) {
      if (e.data == 0) {
        OnSwitchPressed(e);
      } else {
        OnSwitchReleased(e);
      }
    }
  }
  
  if (queue_.idle_time() > 1000 && (mode_ == MODE_PANIC || mode_ == MODE_DISPLAY_AUTOSAVE)) {
    mode_ = MODE_NORMAL;
  }

  if (showing_storage_status() &&
      system_clock.milliseconds() - storage_status_time_ >=
          kStorageStatusTime) {
    mode_ = MODE_NORMAL;
  }

  if (queue_.idle_time() > 3000) {
    queue_.Touch();
  }
}

}  // namespace beads
