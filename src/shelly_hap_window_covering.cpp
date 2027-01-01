/*
 * Copyright (c) Shelly-HomeKit Contributors
 * All rights reserved
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "shelly_hap_window_covering.hpp"

#include <algorithm>
#include <cmath>

#include "mgos.hpp"
#include "mgos_system.hpp"

#include "shelly_hap_input.hpp"
#include "shelly_main.hpp"

namespace shelly {
namespace hap {

// 0 is window covering.
const int DISPLAY_TYPE_WINDOW = 1;
const int DISPLAY_TYPE_GARAGE_DOOR = 2;

WindowCovering::WindowCovering(int id, Input *in0, Input *in1, Output *out0,
                               Output *out1, PowerMeter *pm0, PowerMeter *pm1,
                               struct mgos_config_wc *cfg, ServiceType type)
    : Component(id),
      Service(
          (SHELLY_HAP_IID_BASE_WINDOW_COVERING +
           (SHELLY_HAP_IID_STEP_WINDOW_COVERING * (id - 1))),
          (type == ServiceType::WINDOW ? &kHAPServiceType_Window :

                                       (type == ServiceType::WINDOW_COVERING
                                            ? &kHAPServiceType_WindowCovering
                                            :
#ifdef SUPPORTS_GDO

                                            &kHAPServiceType_GarageDoorOpener
#else
                                            &kHAPServiceType_WindowCovering
#endif
                                        )),
          (type == ServiceType::WINDOW
               ? kHAPServiceDebugDescription_Window
               : (type == ServiceType::WINDOW_COVERING
                      ? kHAPServiceDebugDescription_WindowCovering
                      :
#ifdef SUPPORTS_GDO
                      kHAPServiceDebugDescription_GarageDoorOpener
#else
                      kHAPServiceDebugDescription_WindowCovering
#endif

                  ))),
      cfg_(cfg),
      cur_pos_(cfg_->current_pos),
      tgt_pos_(cfg_->current_pos),
      cur_slat_(cfg_->current_slat),
      tgt_slat_(cfg_->current_slat),
      state_timer_(std::bind(&WindowCovering::RunOnce, this)),
      service_type_(type) {
  if (!cfg_->swap_inputs) {
    in_open_ = in0;
    in_close_ = in1;
  } else {
    in_open_ = in1;
    in_close_ = in0;
  }
  if (!cfg_->swap_outputs) {
    out_open_ = out0;
    out_close_ = out1;
    pm_open_ = pm0;
    pm_close_ = pm1;
  } else {
    out_open_ = out1;
    out_close_ = out0;
    pm_open_ = pm1;
    pm_close_ = pm0;
  }
}

WindowCovering::~WindowCovering() {
  if (in_open_handler_ != Input::kInvalidHandlerID) {
    in_open_->RemoveHandler(in_open_handler_);
  }
  if (in_close_handler_ != Input::kInvalidHandlerID) {
    in_close_->RemoveHandler(in_close_handler_);
  }
  out_open_->SetState(false, "dtor");
  out_close_->SetState(false, "dtor");
  SaveState();
}

Status WindowCovering::Init() {
  uint16_t iid = svc_.iid + 1;
  // Name
  AddNameChar(iid++, cfg_->name);
  // Target Position
  tgt_pos_char_ = new mgos::hap::UInt8Characteristic(
      iid++, &kHAPCharacteristicType_TargetPosition, 0, 100, 1,
      [this](HAPAccessoryServerRef *, const HAPUInt8CharacteristicReadRequest *,
             uint8_t *value) {
        *value = tgt_pos_;
        return kHAPError_None;
      },
      true /* supports_notification */,
      [this](HAPAccessoryServerRef *,
             const HAPUInt8CharacteristicWriteRequest *, uint8_t value) {
        // We need to decouple from the current invocation
        // because we may want to raise a notification on the target position
        // and we can't do that within the write callback.
        mgos::InvokeCB(std::bind(&WindowCovering::HAPSetTgtPos, this, value));
        return kHAPError_None;
      },
      kHAPCharacteristicDebugDescription_TargetPosition);
  AddChar(tgt_pos_char_);
  // Current Position
  cur_pos_char_ = new mgos::hap::UInt8Characteristic(
      iid++, &kHAPCharacteristicType_CurrentPosition, 0, 100, 1,
      [this](HAPAccessoryServerRef *, const HAPUInt8CharacteristicReadRequest *,
             uint8_t *value) {
        *value = cur_pos_;
        return kHAPError_None;
      },
      true /* supports_notification */, nullptr /* write_handler */,
      kHAPCharacteristicDebugDescription_CurrentPosition);
  AddChar(cur_pos_char_);
  // Position State
  pos_state_char_ = new mgos::hap::UInt8Characteristic(
      iid++, &kHAPCharacteristicType_PositionState, 0, 2, 1,
      [this](HAPAccessoryServerRef *, const HAPUInt8CharacteristicReadRequest *,
             uint8_t *value) {
        switch (moving_dir_) {
          case Direction::kNone:
            *value = kHAPCharacteristicValue_PositionState_Stopped;
            break;
          case Direction::kClose:
            *value = kHAPCharacteristicValue_PositionState_GoingToMinimum;
            break;
          case Direction::kOpen:
            *value = kHAPCharacteristicValue_PositionState_GoingToMaximum;
            break;
        }
        return kHAPError_None;
      },
      true /* supports_notification */, nullptr /* write_handler */,
      kHAPCharacteristicDebugDescription_PositionState);
  AddChar(pos_state_char_);
  // Hold Position
  AddChar(new mgos::hap::BoolCharacteristic(
      iid++, &kHAPCharacteristicType_HoldPosition, nullptr /* read_handler */,
      false /* supports_notification */,
      [this](HAPAccessoryServerRef *, const HAPBoolCharacteristicWriteRequest *,
             bool value) {
        if (value) {
          // Raises notifications, that cannot be done within the callback.
          mgos::InvokeCB(std::bind(&WindowCovering::Stop, this, "HAPhold"));
        }
        return kHAPError_None;
      },
      kHAPCharacteristicDebugDescription_HoldPosition));
  // Obstruction Detected
  obst_char_ = new mgos::hap::BoolCharacteristic(
      iid++, &kHAPCharacteristicType_ObstructionDetected,
      [this](HAPAccessoryServerRef *, const HAPBoolCharacteristicReadRequest *,
             bool *value) {
        *value = obstruction_detected_;
        return kHAPError_None;
      },
      true /* supports_notification */, nullptr /* write_handler */,
      kHAPCharacteristicDebugDescription_ObstructionDetected);
  AddChar(obst_char_);

  if (cfg_->slat_enable && service_type_ == ServiceType::WINDOW_COVERING) {
    // Angle is 0 when slats are horizontal (open) and -90 when they are closed.
    iid = svc_.iid + kSlatIIDOffset;
    tgt_slat_char_ = new mgos::hap::IntCharacteristic(
        iid++, &kHAPCharacteristicType_TargetHorizontalTiltAngle, -90, 0, 1,
        [this](HAPAccessoryServerRef *, const HAPIntCharacteristicReadRequest *,
               int32_t *value) {
          *value = SlatToAngle(tgt_slat_);
          return kHAPError_None;
        },
        true /* supports_notification */,
        [this](HAPAccessoryServerRef *,
               const HAPIntCharacteristicWriteRequest *, int32_t value) {
          float slat = (value + 90) / 0.9f;
          mgos::InvokeCB(
              std::bind(&WindowCovering::SetTgtSlat, this, slat, "HAP"));
          return kHAPError_None;
        },
        kHAPCharacteristicDebugDescription_TargetHorizontalTiltAngle);
    AddChar(tgt_slat_char_);
    cur_slat_char_ = new mgos::hap::IntCharacteristic(
        iid++, &kHAPCharacteristicType_CurrentHorizontalTiltAngle, -90, 0, 1,
        [this](HAPAccessoryServerRef *, const HAPIntCharacteristicReadRequest *,
               int32_t *value) {
          *value = SlatToAngle(cur_slat_);
          return kHAPError_None;
        },
        true /* supports_notification */, nullptr /* write_handler */,
        kHAPCharacteristicDebugDescription_CurrentHorizontalTiltAngle);
    AddChar(cur_slat_char_);
  }

#ifdef SUPPORTS_GDO
  if (service_type_ == ServiceType::GARAGE_DOOR) {
    cur_state_char_ = new mgos::hap::UInt8Characteristic(
        iid++, &kHAPCharacteristicType_CurrentDoorState, 0, 4, 1,
        [this](HAPAccessoryServerRef *,
               const HAPUInt8CharacteristicReadRequest *, uint8_t *value) {
          if (cur_pos_ == kFullyClosed) {
            *value = DOOR_STATE_OPEN;
          } else if (cur_pos_ == kFullyOpen) {
            *value = DOOR_STATE_CLOSED;
          } else if (moving_dir_ == Direction::kOpen) {
            *value = DOOR_STATE_OPENING;
          } else if (moving_dir_ == Direction::kClose) {
            *value = DOOR_STATE_CLOSING;
          } else {
            *value = DOOR_STATE_STOPPED;
          }
          return kHAPError_None;
        },
        true /* supports_notification */, nullptr /* write_handler */,
        kHAPCharacteristicDebugDescription_CurrentDoorState);
    AddChar(cur_state_char_);

    tgt_state_char_ = new mgos::hap::UInt8Characteristic(
        iid++, &kHAPCharacteristicType_TargetDoorState, 0, 1, 1,
        [this](HAPAccessoryServerRef *,
               const HAPUInt8CharacteristicReadRequest *, uint8_t *value) {
          *value =
              (tgt_pos_ == kFullyClosed ? DOOR_STATE_OPEN : DOOR_STATE_CLOSED);
          return kHAPError_None;
        },
        true /* supports_notification */,
        [this](HAPAccessoryServerRef *,
               const HAPUInt8CharacteristicWriteRequest *, uint8_t value) {
          float new_tgt_pos =
              (value == DOOR_STATE_OPEN ? kFullyClosed : kFullyOpen);
          mgos::InvokeCB(
              std::bind(&WindowCovering::HAPSetTgtPos, this, new_tgt_pos));
          return kHAPError_None;
        },
        kHAPCharacteristicDebugDescription_TargetDoorState);
    AddChar(tgt_state_char_);
  }
#endif

  switch (static_cast<InMode>(cfg_->in_mode)) {
    case InMode::kSeparateMomentary:
    case InMode::kSeparateToggle:
      in_open_handler_ = in_open_->AddHandler(std::bind(
          &WindowCovering::HandleInputEvent01, this, Direction::kOpen, _1, _2));
      in_close_handler_ =
          in_close_->AddHandler(std::bind(&WindowCovering::HandleInputEvent01,
                                          this, Direction::kClose, _1, _2));
      break;
    case InMode::kSingle:
      in_open_handler_ = in_open_->AddHandler(
          std::bind(&WindowCovering::HandleInputEvent2, this, _1, _2));
      break;
    case InMode::kDetached:
      break;
  }
  move_ms_per_pct_ = TravelMsPerPct();
  if (IsCalibrated()) {
    LOG(LL_INFO, ("WC %d: mp %.2f, mt_ms %d, cur_pos %.2f", id(),
                  cfg_->move_power, cfg_->move_time_ms, cur_pos_));
  } else {
    LOG(LL_INFO, ("WC %d: not calibrated", id()));
  }
  state_timer_.Reset(100, MGOS_TIMER_REPEAT);
  return Status::OK();
}

Component::Type WindowCovering::type() const {
  return Type::kWindowCovering;
}

std::string WindowCovering::name() const {
  return cfg_->name;
}

StatusOr<std::string> WindowCovering::GetInfo() const {
  return mgos::SPrintf(
      "c:%d/%d mp:%.2f ip:%.2f mt_ms:%d cp:%.2f tp:%.2f cs:%.2f md:%d lmd:%d",
      cfg_->calibrated, cfg_->man_cal, cfg_->move_power, cfg_->idle_power_thr,
      cfg_->move_time_ms, cur_pos_, tgt_pos_, (SlatsEnabled() ? cur_slat_ : -1),
      (int) moving_dir_, (int) last_move_dir_);
}

StatusOr<std::string> WindowCovering::GetInfoJSON() const {
  float power = 0, energy = 0;
  for (PowerMeter *pm : {pm_open_, pm_close_}) {
    auto p = pm->GetPowerW();
    if (p.ok()) power += p.ValueOrDie();
    auto e = pm->GetEnergyWH();
    if (e.ok()) energy += e.ValueOrDie();
  }
  return mgos::JSONPrintStringf(
      "{id: %d, type: %d, name: %Q, "
      "in_mode: %d, swap_inputs: %B, swap_outputs: %B, "
      "cal_done: %B, man_cal: %B, move_time_ms: %d, move_power: %d, "
      "state: %d, state_str: %Q, cur_pos: %d, tgt_pos: %d, "
      "display_type: %d, slat_en: %B, slat_open_time_ms: %d, "
      "slat_close_time_ms: %d, slat_step: %d, slat_retain: %B, "
      "slat_precise: %B, cur_slat: %d, tgt_slat: %d, "
      "apower: %.1f, aenergy: %.1f}",
      id(), type(), cfg_->name, cfg_->in_mode, cfg_->swap_inputs,
      cfg_->swap_outputs, cfg_->calibrated, cfg_->man_cal, cfg_->move_time_ms,
      (int) cfg_->move_power, (int) state_, StateStr(state_), (int) cur_pos_,
      (int) tgt_pos_, (int) service_type_, cfg_->slat_enable,
      cfg_->slat_open_time_ms, cfg_->slat_close_time_ms, cfg_->slat_step,
      cfg_->slat_retain, cfg_->slat_precise, (int) (cur_slat_ + 0.5f),
      (int) (tgt_slat_ + 0.5f), power, energy);
}

Status WindowCovering::SetConfig(const std::string &config_json,
                                 bool *restart_required) {
  struct mgos_config_wc cfg = *cfg_;
  cfg.name = nullptr;
  int in_mode = -1;
  int8_t swap_inputs = -1, swap_outputs = -1;
  int8_t man_cal = -1, slat_en = -1, slat_retain = -1, slat_precise = -1;
  int display_type = -1, move_time_ms = -1;
  json_scanf(config_json.c_str(), config_json.size(),
             "{name: %Q, in_mode: %d, swap_inputs: %B, swap_outputs: %B, "
             "display_type: %d, man_cal: %B, move_time_ms: %d, slat_en: %B, "
             "slat_open_time_ms: %d, slat_close_time_ms: %d, slat_step: %d, "
             "slat_retain: %B, slat_precise: %B}",
             &cfg.name, &in_mode, &swap_inputs, &swap_outputs, &display_type,
             &man_cal, &move_time_ms, &slat_en, &cfg.slat_open_time_ms,
             &cfg.slat_close_time_ms, &cfg.slat_step, &slat_retain,
             &slat_precise);
  mgos::ScopedCPtr name_owner((void *) cfg.name);
  // Validate.
  if (cfg.name != nullptr && strlen(cfg.name) > 64) {
    return mgos::Errorf(STATUS_INVALID_ARGUMENT, "invalid %s",
                        "name (too long, max 64)");
  }
  if (in_mode > 3) {
    return mgos::Errorf(STATUS_INVALID_ARGUMENT, "invalid %s", "in_mode");
  }
#ifdef SUPPORTS_GDO
  if (display_type > 2) {
#else
  if (display_type > 1) {
#endif
    return mgos::Errorf(STATUS_INVALID_ARGUMENT, "invalid %s", "display_type");
  }
  // Move time can only be set manually, otherwise it is a result of
  // calibration.
  bool want_man_cal = (man_cal != -1 ? man_cal != 0 : cfg_->man_cal != 0);
  if (want_man_cal) {
    if (move_time_ms != -1) cfg.move_time_ms = move_time_ms;
    if (cfg.move_time_ms < 1000 || cfg.move_time_ms > 300000) {
      return mgos::Errorf(STATUS_INVALID_ARGUMENT, "invalid %s",
                          "move_time_ms");
    }
  }
  if (cfg.slat_open_time_ms < 500 || cfg.slat_open_time_ms > 30000 ||
      cfg.slat_close_time_ms < 500 || cfg.slat_close_time_ms > 30000) {
    return mgos::Errorf(STATUS_INVALID_ARGUMENT, "invalid %s", "slat time");
  }
  if (cfg.slat_step < 1 || cfg.slat_step > 100) {
    return mgos::Errorf(STATUS_INVALID_ARGUMENT, "invalid %s", "slat_step");
  }
  // Apply.
  if (cfg.name != nullptr && strcmp(cfg_->name, cfg.name) != 0) {
    mgos_conf_set_str(&cfg_->name, cfg.name);
    *restart_required = true;
  }
  if (in_mode != -1 && in_mode != cfg_->in_mode) {
    cfg_->in_mode = in_mode;
    *restart_required = true;
  }
  if (swap_inputs != -1 && swap_inputs != cfg_->swap_inputs) {
    cfg_->swap_inputs = swap_inputs;
    *restart_required = true;
  }
  if (swap_outputs != -1 && swap_outputs != cfg_->swap_outputs) {
    cfg_->swap_outputs = swap_outputs;
    // As movement direction is now reversed, position is now incorrect too.
    // Let's re-calibrate.
    cfg_->calibrated = false;
    if (cfg_->man_cal) cfg_->current_pos = kFullyOpen - cfg_->current_pos;
    *restart_required = true;
  }
  if (display_type != -1) {
    service_type_ = static_cast<ServiceType>(display_type);
    cfg_->display_type = display_type;
    *restart_required = true;
  }
  if (want_man_cal != (cfg_->man_cal != 0)) {
    cfg_->man_cal = want_man_cal;
    *restart_required = true;
  }
  if (cfg.move_time_ms != cfg_->move_time_ms) {
    cfg_->move_time_ms = cfg.move_time_ms;
    *restart_required = true;
  }
  if (slat_en != -1 && slat_en != cfg_->slat_enable) {
    cfg_->slat_enable = slat_en;
    // Position of slats has not been tracked, this is a guess.
    cfg_->current_slat = (cur_pos_ == kFullyOpen ? kFullyOpen : kFullyClosed);
    *restart_required = true;
  }
  if (cfg.slat_open_time_ms != cfg_->slat_open_time_ms ||
      cfg.slat_close_time_ms != cfg_->slat_close_time_ms) {
    cfg_->slat_open_time_ms = cfg.slat_open_time_ms;
    cfg_->slat_close_time_ms = cfg.slat_close_time_ms;
    *restart_required = true;  // Stops movement in progress.
  }
  cfg_->slat_step = cfg.slat_step;
  if (slat_retain != -1) cfg_->slat_retain = slat_retain;
  if (slat_precise != -1) cfg_->slat_precise = slat_precise;
  return Status::OK();
}

Status WindowCovering::SetState(const std::string &state_json) {
  int state = -2, tgt_pos = -2, tgt_slat = -2;
  json_scanf(state_json.c_str(), state_json.size(),
             "{state: %d, tgt_pos: %d, tgt_slat: %d}", &state, &tgt_pos,
             &tgt_slat);
  if (state != -2 && strcmp(StateStr(static_cast<State>(state)), "???") == 0) {
    return mgos::Errorf(STATUS_INVALID_ARGUMENT, "invalid %s", "state");
  }
  if (state >= 0) {
    tgt_state_ = static_cast<State>(state);
    if (state_ != State::kIdle) {
      SetInternalState(State::kStop);
    }
    return Status::OK();
  }
  if (tgt_slat != -2 && !SlatsEnabled()) {
    return mgos::Errorf(STATUS_INVALID_ARGUMENT, "invalid %s", "tgt_slat");
  }
  if (tgt_pos >= 0) {
    if (tgt_pos == 0 && tgt_slat < 0) CloseSlats("RPC");
    SetTgtPos(tgt_pos, "RPC");
    tgt_pos_explicit_ = (tgt_pos != kFullyClosed && tgt_pos != kFullyOpen);
  } else if (tgt_pos == -1) {
    Stop("RPC");
  }
  if (tgt_slat >= 0) SetTgtSlat(tgt_slat, "RPC");
  return Status::OK();
}

bool WindowCovering::IsIdle() {
  return (state_ == State::kIdle);
}

// static
const char *WindowCovering::StateStr(State state) {
  switch (state) {
    case State::kNone:
      return "none";
    case State::kIdle:
      return "idle";
    case State::kPreCal0:
      return "precal0";
    case State::kCal0:
      return "cal0";
    case State::kPostCal0:
      return "postcal0";
    case State::kPreCal1:
      return "precal1";
    case State::kCal1:
      return "cal1";
    case State::kPostCal1:
      return "postcal1";
    case State::kMove:
      return "move";
    case State::kSlat:
      return "slat";
    case State::kRampUp:
      return "rampup";
    case State::kMoving:
      return "moving";
    case State::kStop:
      return "stop";
    case State::kStopping:
      return "stopping";
    case State::kError:
      return "error";
  }
  return "???";
}

// static
float WindowCovering::TrimPos(float pos) {
  if (pos < kFullyClosed) {
    pos = kFullyClosed;
  } else if (pos > kFullyOpen) {
    pos = kFullyOpen;
  }
  return pos;
}

void WindowCovering::SaveState() {
  mgos_sys_config_save(&mgos_sys_config, false /* try_once */, NULL /* msg */);
}

void WindowCovering::SetInternalState(State new_state) {
  if (state_ == new_state) return;
  LOG(LL_INFO, ("WC %d: State: %s -> %s (%d -> %d)", id(), StateStr(state_),
                StateStr(new_state), (int) state_, (int) new_state));
  state_ = new_state;
  begin_ = mgos_uptime_micros();
}

bool WindowCovering::IsCalibrated() const {
  return cfg_->calibrated || cfg_->man_cal;
}

bool WindowCovering::SlatsEnabled() const {
  return tgt_slat_char_ != nullptr;
}

// static
int WindowCovering::SlatToAngle(float slat) {
  return (int) (slat * 0.9f + 0.5f) - 90;
}

float WindowCovering::SlatMoveMs(Direction dir, float from, float to) const {
  return (dir == Direction::kOpen
              ? (to - from) / 100 * cfg_->slat_open_time_ms
              : (from - to) / 100 * cfg_->slat_close_time_ms);
}

// Time it takes to move by one percent once slats have turned.
float WindowCovering::TravelMsPerPct() const {
  float ms = cfg_->move_time_ms;
  // Closing time has been measured, slats turn at the beginning of it.
  if (SlatsEnabled() && ms > 2 * cfg_->slat_close_time_ms) {
    ms -= cfg_->slat_close_time_ms;
  }
  return ms / 100;
}

float WindowCovering::TrackSlats() {
  float ms = (mgos_uptime_micros() - move_begin_) / 1000;
  if (!SlatsEnabled() || moving_dir_ == Direction::kNone) return ms;
  const float end =
      (moving_dir_ == Direction::kOpen ? kFullyOpen : kFullyClosed);
  const float turn_ms = SlatMoveMs(moving_dir_, move_start_slat_, end);
  if (ms >= turn_ms) {
    cur_slat_ = end;
    ms -= turn_ms;
  } else {
    cur_slat_ = move_start_slat_ + (end - move_start_slat_) * ms / turn_ms;
    ms = 0;
  }
  cfg_->current_slat = cur_slat_;
  return ms;
}

void WindowCovering::SetTgtSlat(float new_tgt_slat, const char *src) {
  if (!SlatsEnabled()) return;
  new_tgt_slat = TrimPos(new_tgt_slat);
  LOG(LL_INFO, ("WC %d: Tgt slat %.2f -> %.2f (%s)", id(), tgt_slat_,
                new_tgt_slat, src));
  tgt_slat_ = new_tgt_slat;
  slat_pending_ = true;
  slat_retained_ = false;
  slat_req_ts_ = mgos_uptime_micros();
  tgt_slat_char_->RaiseEvent();
}

// If the cover is down but slats are open, closing it means closing slats.
bool WindowCovering::CloseSlats(const char *src) {
  if (!SlatsEnabled() || cur_pos_ != kFullyClosed ||
      cur_slat_ == kFullyClosed) {
    return false;
  }
  SetTgtSlat(kFullyClosed, src);
  return true;
}

void WindowCovering::Stop(const char *src) {
  // Run state machine before to update cur_pos_.
  RunOnce();
  slat_pending_ = false;
  SetTgtPos(cur_pos_, src);
  if (state_ >= State::kPreCal0 && state_ <= State::kPostCal1) {
    SetInternalState(State::kStop);
  }
  RunOnce();
}

void WindowCovering::RunSlats() {
  if (!SlatsEnabled() || !IsCalibrated()) return;
  if (slat_pending_) {
    if (cur_pos_ == kFullyOpen) {
      // There is nothing to turn. However, change of position may be on the
      // way, they are separate requests when a scene is activated.
      if (mgos_uptime_micros() - slat_req_ts_ < 2000000) return;
      slat_pending_ = false;
    } else if (std::abs(tgt_slat_ - cur_slat_) < 0.5f ||
               (slat_retained_ && cur_pos_ == kFullyClosed)) {
      slat_pending_ = false;
    } else {
      Direction dir =
          (tgt_slat_ > cur_slat_ ? Direction::kOpen : Direction::kClose);
      slat_to_ = tgt_slat_;
      // Until the lower edge has moved this far, bottom end can be reached
      // without raising the cover noticeably.
      const float near_ms = cur_pos_ * TravelMsPerPct();
      float extra_ms = 0;
      if (cfg_->slat_precise && cur_slat_ != kFullyClosed &&
          near_ms < cfg_->slat_open_time_ms) {
        // Start from a known position.
        dir = Direction::kClose;
        slat_to_ = kFullyClosed;
        extra_ms = near_ms;
      }
      if (slat_to_ == kFullyClosed && near_ms < cfg_->slat_open_time_ms &&
          (extra_ms > 0 || cur_pos_ == kFullyClosed)) {
        // Motor stops at the end by itself, make sure it gets there.
        extra_ms += 300;
      }
      int ms = SlatMoveMs(dir, cur_slat_, slat_to_) + extra_ms;
      slat_ms_ = std::max(ms, 20);
      LOG(LL_INFO, ("WC %d: Slats %.2f -> %.2f, %d ms", id(), cur_slat_,
                    slat_to_, slat_ms_));
      SetInternalState(State::kSlat);
      Move(dir);
      // This has to be more precise than everything else.
      state_timer_.Reset(slat_ms_, MGOS_TIMER_REPEAT);
      return;
    }
  }
  // At rest, report what has changed.
  if (tgt_slat_ != cur_slat_) {
    tgt_slat_ = cur_slat_;
    tgt_slat_char_->RaiseEvent();
  }
  const int8_t angle = SlatToAngle(cur_slat_);
  if (angle != reported_angle_) {
    reported_angle_ = angle;
    cur_slat_char_->RaiseEvent();
  }
}

void WindowCovering::SetCurPos(float new_cur_pos, float p) {
  new_cur_pos = TrimPos(new_cur_pos);
  if (new_cur_pos == cur_pos_) return;
  LOG_EVERY_N(LL_INFO, 8,
              ("WC %d: Cur pos %.2f -> %.2f, P = %.2f", id(), cur_pos_,
               new_cur_pos, p));
  cur_pos_ = new_cur_pos;
  cfg_->current_pos = cur_pos_;
#ifdef SUPPORTS_GDO
  if (service_type_ == ServiceType::GARAGE_DOOR) {
    cur_state_char_->RaiseEvent();
  } else {
#endif
    cur_pos_char_->RaiseEvent();
#ifdef SUPPORTS_GDO
  }
#endif
}

void WindowCovering::SetTgtPos(float new_tgt_pos, const char *src) {
  new_tgt_pos = TrimPos(new_tgt_pos);
  if (new_tgt_pos == tgt_pos_) return;
  LOG(LL_INFO,
      ("WC %d: Tgt pos %.2f -> %.2f (%s)", id(), tgt_pos_, new_tgt_pos, src));
  tgt_pos_ = new_tgt_pos;
  tgt_pos_explicit_ = false;
#ifdef SUPPORTS_GDO
  if (service_type_ == ServiceType::GARAGE_DOOR) {
    tgt_state_char_->RaiseEvent();
  } else {
#endif
    tgt_pos_char_->RaiseEvent();
#ifdef SUPPORTS_GDO
  }
#endif
}

// We want tile taps to cycle the open-stop-close-stop sequence.
// Problem is, tile taps behave as "prefer close": Home will send
// 0 ("fully close") if tile is tapped while in the intermediate position.
// We try to detect this case and ignore the target setting, instead
// we use the opposite of last action. This results in more natural and
// intuitive behavior (originally requested in
// https://github.com/mongoose-os-apps/shelly-homekit/issues/181).
// However, this causes issues with automations (reported in
// https://github.com/mongoose-os-apps/shelly-homekit/issues/254).
// To address this, we "expire" last state after 1 minute. This provides
// intuitive behavior within short time span so short-term interactive use
// is unaffected and allow automated changes to work properly.
void WindowCovering::HAPSetTgtPos(float value) {
  Direction lmd = last_move_dir_;
  // If last action was a while ago, ignore it.
  if (mgos_uptime_micros() - last_hap_set_tgt_pos_ > 60 * 1000000) {
    lmd = Direction::kNone;
  }

  LOG(LL_INFO, ("WC %d: HAPSetTgtPos %.2f cur %.2f tgt %.2f lmd %d", id(),
                value, cur_pos_, tgt_pos_, (int) lmd));

#ifdef SUPPORTS_GDO
  if (service_type_ == ServiceType::GARAGE_DOOR) {
    if (value == kFullyClosed) {
      SetTgtPos(kFullyClosed, "HAP");
    } else if (value == kFullyOpen) {
      SetTgtPos(kFullyOpen, "HAP");
    } else {
      if (cur_pos_ == kFullyClosed) {
        SetTgtPos(kFullyOpen, "HAP");
      } else {
        SetTgtPos(kFullyClosed, "HAP");
      }
    }
    last_hap_set_tgt_pos_ = mgos_uptime_micros();
    if (state_ == State::kIdle) {
      state_timer_.Reset(1, MGOS_TIMER_REPEAT);
    }
    return;
  }
#endif

  // State machine will do that a bit later, there may also be a request for
  // slats.
  if (value == kFullyClosed && !slat_pending_ && CloseSlats("HAP")) return;

  const bool intermediate = (value != kFullyClosed && value != kFullyOpen);
  // A tap on the tile only opens the cover if it is closed or closing.
  const bool open_slider = (value == kFullyOpen && tgt_pos_ != kFullyClosed);
  // Position was chosen with the slider and not by stopping the cover halfway:
  // no need to guess, a tap closes it.
  const bool close_slider =
      (value == kFullyClosed && moving_dir_ == Direction::kNone &&
       tgt_pos_explicit_);

  // If the specified position is intermediate or we have no basis for guessing,
  // just do what we are told.
  if (intermediate || open_slider || close_slider || lmd == Direction::kNone) {
    SetTgtPos(value, "HAP");
    tgt_pos_explicit_ = intermediate;
  } else if ((value == kFullyClosed &&
              (cur_pos_ == kFullyClosed || tgt_pos_ == kFullyClosed)) ||
             (value == kFullyOpen &&
              (cur_pos_ == kFullyOpen || tgt_pos_ == kFullyOpen))) {
    // Nothing to do.
  } else {
    // This is most likely a tap on the tile.
    HandleInputSingle("HAPalt");
  }
  last_hap_set_tgt_pos_ = mgos_uptime_micros();
  // Run state machine immediately to improve reaction time,
  RunOnce();
}

WindowCovering::Direction WindowCovering::GetDesiredMoveDirection() {
  if (tgt_pos_ == kNotSet) return Direction::kNone;
  float pos_diff = tgt_pos_ - cur_pos_;
  if (!IsCalibrated() || std::abs(pos_diff) < 0.5) {
    return Direction::kNone;
  }
  return (pos_diff > 0 ? Direction::kOpen : Direction::kClose);
}

void WindowCovering::Move(Direction dir) {
  const char *ss = StateStr(state_);
  bool want_open = false, want_close = false;
  if (IsCalibrated()) {
    switch (dir) {
      case Direction::kNone:
        break;
      case Direction::kOpen:
        want_open = true;
        break;
      case Direction::kClose:
        want_close = true;
        break;
    }
  }
  out_open_->SetState(want_open, ss);
  out_close_->SetState(want_close, ss);
  if (moving_dir_ != dir) {
    TrackSlats();
    move_start_slat_ = cur_slat_;
    move_begin_ = mgos_uptime_micros();
#ifdef SUPPORTS_GDO
    if (service_type_ == ServiceType::GARAGE_DOOR) {
      cur_state_char_->RaiseEvent();
      tgt_state_char_->RaiseEvent();
    } else {
#endif
      pos_state_char_->RaiseEvent();
#ifdef SUPPORTS_GDO
    }
#endif
  }
  moving_dir_ = dir;
  // Turning slats does not count, see HAPSetTgtPos().
  if (dir != Direction::kNone && state_ != State::kSlat) {
    last_move_dir_ = dir;
  }
}

void WindowCovering::RunOnce() {
  const char *ss = StateStr(state_);
  if (state_ != State::kIdle) {
    LOG(LL_DEBUG, ("WC %d: %s md %d pos %.2f -> %.2f", id(), ss,
                   (int) moving_dir_, cur_pos_, tgt_pos_));
  }
  switch (state_) {
    case State::kNone:
    case State::kIdle: {
      if (tgt_state_ != State::kNone && tgt_state_ != state_) {
        SetInternalState(tgt_state_);
        tgt_state_ = State::kNone;
        break;
      }
      if (GetDesiredMoveDirection() != Direction::kNone) {
        if (SlatsEnabled() && cfg_->slat_retain && !slat_pending_ &&
            tgt_pos_ != kFullyOpen && tgt_pos_ != kFullyClosed &&
            cur_pos_ != kFullyOpen) {
          SetTgtSlat(cur_slat_, "retain");
          slat_retained_ = true;
        }
        SetInternalState(State::kMove);
      } else {
        RunSlats();
      }
      break;
    }
    case State::kSlat: {
      int64_t elapsed_ms = (mgos_uptime_micros() - begin_) / 1000;
      const bool done = (elapsed_ms + 1 >= slat_ms_);
      // Go on unless it has been stopped or there is something else to do.
      const bool move = (GetDesiredMoveDirection() != Direction::kNone);
      if (!done && slat_pending_ && !move) {
        state_timer_.Reset(slat_ms_ - elapsed_ms, MGOS_TIMER_REPEAT);
        break;
      }
      Move(Direction::kNone);
      if (done) {
        // Time above is measured, this is what it is supposed to be.
        cur_slat_ = slat_to_;
        cfg_->current_slat = cur_slat_;
        // Cover has been closed completely on the way.
        if (slat_to_ == kFullyClosed && cfg_->slat_precise &&
            cur_pos_ * TravelMsPerPct() < cfg_->slat_open_time_ms) {
          if (!move) SetTgtPos(kFullyClosed, ss);
          SetCurPos(kFullyClosed, -1);
        }
      }
      state_timer_.Reset(100, MGOS_TIMER_REPEAT);
      SetInternalState(State::kStop);
      break;
    }
    case State::kPreCal0: {
      out_open_->SetState(false, ss);
      out_close_->SetState(false, ss);
      LOG(LL_INFO, ("Begin calibration"));
      cfg_->calibrated = false;
      SaveState();
      out_open_->SetState(true, ss);
      out_close_->SetState(false, ss);
      SetInternalState(State::kCal0);
      break;
    }
    case State::kCal0: {
      auto p0v = pm_open_->GetPowerW();
      if (!p0v.ok()) {
        LOG(LL_ERROR, ("PM error"));
        SetInternalState(State::kError);
        break;
      }
      const float p0 = p0v.ValueOrDie();
      LOG_EVERY_N(LL_INFO, 8, ("WC %d: P0 = %.3f", id(), p0));
      if (p0 < cfg_->idle_power_thr &&
          (mgos_uptime_micros() - begin_ > cfg_->max_ramp_up_time_ms * 1000)) {
        out_open_->SetState(false, ss);
        SetInternalState(State::kPostCal0);
      }
      break;
    }
    case State::kPostCal0: {
      out_open_->SetState(false, ss);
      out_close_->SetState(false, ss);
      SetInternalState(State::kPreCal1);
      break;
    }
    case State::kPreCal1: {
      out_open_->SetState(false, ss);
      out_close_->SetState(true, ss);
      p_sum_ = 0;
      p_num_ = 0;
      SetInternalState(State::kCal1);
      break;
    }
    case State::kCal1: {
      auto p1v = pm_close_->GetPowerW();
      if (!p1v.ok()) {
        LOG(LL_ERROR, ("PM error"));
        SetInternalState(State::kError);
        break;
      }
      const float p1 = p1v.ValueOrDie();
      int move_time_ms = (mgos_uptime_micros() - begin_) / 1000;
      LOG_EVERY_N(LL_INFO, 8, ("WC %d: P1 = %.3f", id(), p1));
      if (p1 < cfg_->idle_power_thr &&
          move_time_ms > cfg_->max_ramp_up_time_ms) {
        out_close_->SetState(false, StateStr(state_));
        float move_power = p_sum_ / p_num_;
        LOG(LL_INFO, ("WC %d: calibration done, move_time %d, move_power %.3f",
                      id(), move_time_ms, move_power));
        cfg_->move_time_ms = move_time_ms;
        cfg_->move_power = move_power;
        move_ms_per_pct_ = TravelMsPerPct();
        SetInternalState(State::kPostCal1);
      } else {
        p_sum_ += p1;
        p_num_++;
      }
      break;
    }
    case State::kPostCal1: {
      cfg_->calibrated = true;
      cur_slat_ = kFullyClosed;
      cfg_->current_slat = cur_slat_;
      SetCurPos(kFullyClosed, -1);
      SaveState();
      SetTgtPos((kFullyOpen - kFullyClosed) / 2, "postcal1");
      SetInternalState(State::kIdle);
      break;
    }
    case State::kMove: {
      Direction dir = GetDesiredMoveDirection();
      if (dir == Direction::kNone ||
          (dir == Direction::kClose && cur_pos_ == kFullyClosed) ||
          (dir == Direction::kOpen && cur_pos_ == kFullyOpen)) {
        SetInternalState(State::kStop);
        break;
      }
      if (obstruction_detected_) {
        obstruction_detected_ = false;
        obst_char_->RaiseEvent();
      }
      move_start_pos_ = cur_pos_;
      obstruction_begin_ = 0;
      Move(dir);
      SetInternalState(State::kRampUp);
      break;
    }
    case State::kRampUp: {
      if (cfg_->man_cal) {
        // Power consumption is not known.
        SetInternalState(State::kMoving);
        break;
      }
      auto *pm = (moving_dir_ == Direction::kOpen ? pm_open_ : pm_close_);
      auto pmv = pm->GetPowerW();
      float p = -1;
      if (pmv.ok()) {
        p = pmv.ValueOrDie();
      } else {
        LOG(LL_ERROR, ("PM error"));
        tgt_state_ = State::kError;
        SetInternalState(State::kStop);
        break;
      }
      LOG(LL_INFO, ("P = %.2f -> %.2f", p, cfg_->move_power));
      if (p >= cfg_->move_power * 0.75) {
        SetInternalState(State::kMoving);
        break;
      }
      int elapsed_us = (mgos_uptime_micros() - begin_);
      if (elapsed_us > cfg_->max_ramp_up_time_ms * 1000) {
        LOG(LL_ERROR, ("Failed to start moving"));
        tgt_state_ = State::kError;
        SetInternalState(State::kStop);
      }
      break;
    }
    case State::kMoving: {
      int64_t now = mgos_uptime_micros();
      int moving_time_ms = (now - begin_) / 1000;
      float pos_diff = moving_time_ms / move_ms_per_pct_;
      if (SlatsEnabled()) {
        // While slats are turning, the cover does not go up or down.
        pos_diff = TrackSlats() / move_ms_per_pct_;
      }
      float new_cur_pos =
          (moving_dir_ == Direction::kOpen ? move_start_pos_ + pos_diff
                                           : move_start_pos_ - pos_diff);
      auto *pm = (moving_dir_ == Direction::kOpen ? pm_open_ : pm_close_);
      auto pmv = pm->GetPowerW();
      float p = -1;
      if (pmv.ok()) {
        p = pmv.ValueOrDie();
      } else if (!cfg_->man_cal) {
        LOG(LL_ERROR, ("PM error"));
        tgt_state_ = State::kError;
        SetInternalState(State::kStop);
        break;
      }
      SetCurPos(new_cur_pos, p);
      float too_much_power = cfg_->move_power * cfg_->obstruction_power_coeff;
      int too_long_time = cfg_->move_time_ms * cfg_->obstruction_time_coeff;
      if (p > too_much_power) {
        if (obstruction_begin_ == 0) obstruction_begin_ = now;
      } else {
        obstruction_begin_ = 0;
      }
      if (cfg_->man_cal) {
        // Obstructions cannot be detected.
      } else if ((p > too_much_power &&
                  (now - obstruction_begin_ >
                   cfg_->obstruction_duration_ms * 1000)) ||
                 (p > cfg_->idle_power_thr && moving_time_ms > too_long_time)) {
        obstruction_detected_ = true;
        obst_char_->RaiseEvent();
        LOG(LL_ERROR, ("Obstruction: p = %.2f t = %d", p, moving_time_ms));
        tgt_state_ = State::kError;
        SetInternalState(State::kStop);
        break;
      }
      Direction want_move_dir = GetDesiredMoveDirection();
      bool reverse =
          (want_move_dir != moving_dir_ && want_move_dir != Direction::kNone);
      // If moving to one of the limit positions, keep moving
      // until no current is flowing.
      if (((tgt_pos_ == kFullyOpen && moving_dir_ == Direction::kOpen) ||
           (tgt_pos_ == kFullyClosed && moving_dir_ == Direction::kClose)) &&
          !reverse) {
        if (cfg_->man_cal) {
          // Go on for a bit longer, motor stops at the end by itself.
          if (moving_time_ms < cfg_->move_time_ms * 1.1f) break;
          SetCurPos(tgt_pos_, p);
        } else if (p > cfg_->idle_power_thr ||
                   (now - begin_ < cfg_->max_ramp_up_time_ms * 1000)) {
          // Still moving or ramping up.
          break;
        } else {
          float pos =
              (moving_dir_ == Direction::kOpen ? kFullyOpen : kFullyClosed);
          SetCurPos(pos, p);
        }
      } else if (want_move_dir == moving_dir_) {
        // Still moving.
        break;
      } else {
        // We stoped moving. Reconcile target position with current,
        // pretend we wanted to be exactly where we ended up.
        if (std::abs(tgt_pos_ - cur_pos_) < 1) {
          const bool was_explicit = tgt_pos_explicit_;
          SetTgtPos(cur_pos_, "fixup");
          tgt_pos_explicit_ = was_explicit;
        }
      }
      Move(Direction::kNone);  // Stop moving immediately to minimize error.
      SetInternalState(State::kStop);
      break;
    }
    case State::kStop: {
      Move(Direction::kNone);
      SaveState();
      SetInternalState(State::kStopping);
      break;
    }
    case State::kStopping: {
      // Do not reverse the motor immediately.
      if ((cfg_->man_cal || SlatsEnabled()) &&
          mgos_uptime_micros() - begin_ < 500000) {
        break;
      }
      if (cfg_->man_cal) {
        SetInternalState(State::kIdle);
        break;
      }
      float p0 = 0, p1 = 0;
      auto p0v = pm_open_->GetPowerW();
      if (p0v.ok()) p0 = p0v.ValueOrDie();
      auto p1v = pm_close_->GetPowerW();
      if (p1v.ok()) p1 = p1v.ValueOrDie();
      if (p0 < cfg_->idle_power_thr && p1 < cfg_->idle_power_thr) {
        SetInternalState(State::kIdle);
      }
      break;
    }
    case State::kError: {
      Move(Direction::kNone);
      slat_pending_ = false;
      SetTgtPos(cur_pos_, "error");
      SetInternalState(State::kIdle);
      break;
    }
  }
}

void WindowCovering::HandleInputEvent01(Direction dir, Input::Event ev,
                                        bool state) {
  if (!IsCalibrated()) {
    HandleInputEventNotCalibrated();
    return;
  }
  const float pos = (dir == Direction::kOpen ? kFullyOpen : kFullyClosed);
  // With slats, short press turns them and long press moves the cover.
  const bool turn_slats =
      (SlatsEnabled() && cfg_->in_mode == (int) InMode::kSeparateMomentary);
  if (turn_slats && ev == Input::Event::kLong && pressed_dir_ == dir) {
    pressed_dir_ = Direction::kNone;
    last_move_dir_ = dir;
    if (dir == Direction::kClose) CloseSlats("ext");
    SetTgtPos(pos, "ext");
    RunOnce();
    return;
  }
  if (ev != Input::Event::kChange) return;
  bool stop = false;
  bool is_toggle = (cfg_->in_mode == (int) InMode::kSeparateToggle);
  if (state) {
    pressed_dir_ = Direction::kNone;
    if (moving_dir_ != Direction::kNone) {
      stop = true;
    } else if (turn_slats) {
      pressed_dir_ = dir;
    } else {
      last_move_dir_ = dir;
      if (dir == Direction::kClose) CloseSlats("ext");
      SetTgtPos(pos, "ext");
    }
  } else if (is_toggle && moving_dir_ == dir) {
    stop = true;
  } else if (turn_slats && pressed_dir_ == dir) {
    pressed_dir_ = Direction::kNone;
    float step = (dir == Direction::kOpen ? cfg_->slat_step : -cfg_->slat_step);
    if (cur_pos_ != kFullyOpen) SetTgtSlat(cur_slat_ + step, "ext");
  }
  if (stop) {
    Stop("ext");
    return;
  }
  // Run the state machine immediately for quicker response.
  RunOnce();
}

void WindowCovering::HandleInputEvent2(Input::Event ev, bool state) {
  if (!IsCalibrated()) {
    HandleInputEventNotCalibrated();
    return;
  }
  if (ev != Input::Event::kChange) return;
  if (!state) return;
  HandleInputSingle("ext");
  // Run the state machine immediately for quicker response.
  RunOnce();
}

void WindowCovering::HandleInputEventNotCalibrated() {
  if (state_ != State::kIdle) return;
  bool want_open = (in_open_ != nullptr && in_open_->GetState());
  bool is_open = out_open_->GetState();
  bool want_close = (in_close_ != nullptr && in_close_->GetState());
  bool is_close = out_close_->GetState();
  // Don't allow both at the same time and sudden transitions.
  if ((want_open && want_close) || (want_open && is_close) ||
      (want_close && is_open)) {
    want_open = want_close = false;
  }
  out_open_->SetState(want_open, "ext");
  out_close_->SetState(want_close, "ext");
}

void WindowCovering::HandleInputSingle(const char *src) {
  if (state_ == State::kSlat) {
    Stop(src);
    return;
  }
  switch (moving_dir_) {
    case Direction::kNone: {
      if (cur_pos_ == kFullyClosed) {
        SetTgtPos(kFullyOpen, src);
      } else if (cur_pos_ == kFullyOpen || last_move_dir_ == Direction::kOpen) {
        SetTgtPos(kFullyClosed, src);
      } else {
        SetTgtPos(kFullyOpen, src);
      }
      break;
    }
    // Stop.
    case Direction::kOpen:
      SetTgtPos(cur_pos_ + 1, src);
      break;
    case Direction::kClose:
      SetTgtPos(cur_pos_ - 1, src);
      break;
  }
}

void CreateHAPWC(int id, Input *in1, Input *in2, Output *out1, Output *out2,
                 PowerMeter *pm1, PowerMeter *pm2,
                 const struct mgos_config_wc *wc_cfg,
                 const struct mgos_config_in *in1_cfg,
                 const struct mgos_config_in *in2_cfg,
                 std::vector<std::unique_ptr<Component>> *comps,
                 std::vector<std::unique_ptr<mgos::hap::Accessory>> *accs,
                 HAPAccessoryServerRef *svr) {
  auto im = static_cast<hap::WindowCovering::InMode>(wc_cfg->in_mode);
  // Determine service type based on display_type configuration
  auto service_type = hap::WindowCovering::ServiceType::WINDOW_COVERING;
  if (wc_cfg->display_type == DISPLAY_TYPE_WINDOW) {
    service_type = hap::WindowCovering::ServiceType::WINDOW;
  }
#ifdef SUPPORTS_GDO
  else if (wc_cfg->display_type == DISPLAY_TYPE_GARAGE_DOOR) {
    service_type = hap::WindowCovering::ServiceType::GARAGE_DOOR;
  }
#endif
  std::unique_ptr<hap::WindowCovering> wc(
      new hap::WindowCovering(id, in1, in2, out1, out2, pm1, pm2,
                              (struct mgos_config_wc *) wc_cfg, service_type));
  if (wc == nullptr || !wc->Init().ok()) {
    return;
  }
  if (service_type == hap::WindowCovering::ServiceType::WINDOW ||
      wc_cfg->display_type == DISPLAY_TYPE_GARAGE_DOOR) {
    wc->set_primary(true);
  }
  switch (im) {
    case hap::WindowCovering::InMode::kSeparateMomentary:
    case hap::WindowCovering::InMode::kSeparateToggle: {
      // Single accessory with a single primary service.
      mgos::hap::Accessory *pri_acc = (*accs)[0].get();
      HAPAccessoryCategory cat = kHAPAccessoryCategory_WindowCoverings;
      if (service_type == hap::WindowCovering::ServiceType::WINDOW) {
        cat = kHAPAccessoryCategory_Windows;
      } else if (wc_cfg->display_type == DISPLAY_TYPE_GARAGE_DOOR) {
        cat = kHAPAccessoryCategory_GarageDoorOpeners;
      }
      pri_acc->SetCategory(cat);
      pri_acc->AddService(wc.get());
      break;
    }
    case hap::WindowCovering::InMode::kSingle:
    case hap::WindowCovering::InMode::kDetached: {
      // non primary
      HAPAccessoryCategory cat = kHAPAccessoryCategory_BridgedAccessory;
      if (wc_cfg->display_type == DISPLAY_TYPE_GARAGE_DOOR) {
        cat = kHAPAccessoryCategory_GarageDoorOpeners;
      }
      std::unique_ptr<mgos::hap::Accessory> acc(
          new mgos::hap::Accessory(SHELLY_HAP_AID_BASE_WINDOW_COVERING + id,
                                   cat, wc_cfg->name, GetIdentifyCB(), svr));
      acc->AddHAPService(&mgos_hap_accessory_information_service);
      acc->AddService(wc.get());
      accs->push_back(std::move(acc));
      if (im == hap::WindowCovering::InMode::kDetached) {
        hap::CreateHAPInput(1, in1_cfg, comps, accs, svr);
        hap::CreateHAPInput(2, in2_cfg, comps, accs, svr);
      } else if (wc_cfg->swap_inputs) {
        hap::CreateHAPInput(1, in1_cfg, comps, accs, svr);
      } else {
        hap::CreateHAPInput(2, in2_cfg, comps, accs, svr);
      }
      break;
    }
  }
  comps->emplace(comps->begin(), std::move(wc));
}

}  // namespace hap
}  // namespace shelly
