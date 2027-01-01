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

#pragma once

#include <memory>
#include <vector>

#include "mgos_hap_chars.hpp"
#include "mgos_hap_service.hpp"
#include "mgos_sys_config.h"
#include "mgos_timers.hpp"

#include "shelly_common.hpp"
#include "shelly_component.hpp"
#include "shelly_input.hpp"
#include "shelly_output.hpp"

namespace shelly {
namespace hap {

// Common base for Switch, Outlet and Lock services.
class GarageDoorOpener : public Component, public mgos::hap::Service {
 public:
  GarageDoorOpener(int id, Input *in_close, Input *in_open, Output *out_open,
                   Output *out_close, struct mgos_config_gdo *cfg);
  virtual ~GarageDoorOpener();

  // Component interface impl.
  Type type() const override;
  std::string name() const override;
  Status Init() override;
  StatusOr<std::string> GetInfo() const override;
  StatusOr<std::string> GetInfoJSON() const override;
  Status SetConfig(const std::string &config_json,
                   bool *restart_required) override;
  Status SetState(const std::string &state_json) override;
  bool IsIdle() override;

 private:
  // NB: Values correspond to HAP Current Door State values.
  enum class State {
    kOpen = 0,
    kClosed = 1,
    kOpening = 2,
    kClosing = 3,
    kStopped = 4,
  };

  // State of a contact, ignores short changes.
  struct Contact {
    Input *in;
    bool state = false;
    int64_t changed = 0;  // When it became different from state, 0 - it is not.

    explicit Contact(Input *input) : in(input) {
    }
    void Init();
    void Update(int delay_ms);
  };

  static const char *StateStr(State state);

  void GetInputsState(int *is_closed, int *is_open) const;
  // Whether the door has left the contact. It can spring back a bit when it
  // gets to the end.
  bool HasLeft(const Contact &contact) const;
  int64_t ElapsedMs() const;  // Since the last change of the state.
  void SetCurState(State new_state);
  void SetTgtState(State new_state, const char *source);
  void ToggleState(const char *source);
  HAPError HAPTgtStateWrite(HAPAccessoryServerRef *svr,
                            const HAPUInt8CharacteristicWriteRequest *req,
                            uint8_t value);

  void RunOnce();

  Contact in_close_, in_open_;
  Output *out_close_, *out_open_;
  struct mgos_config_gdo *cfg_;

  mgos::Timer state_timer_;

  mgos::hap::Characteristic *cur_state_char_ = nullptr;
  mgos::hap::Characteristic *tgt_state_char_ = nullptr;
  mgos::hap::Characteristic *obst_char_ = nullptr;

  State cur_state_;
  State tgt_state_;
  State pre_stopped_state_;
  int64_t begin_ = 0;
  bool obstruction_detected_ = false;
  // Movement was detected by a contact, there was no command.
  bool moved_externally_ = false;
};

void CreateHAPGDO(int id, Input *in_close, Input *in_open, Output *out_close,
                  Output *out_open, const struct mgos_config_gdo *gdo_cfg,
                  std::vector<std::unique_ptr<Component>> *comps,
                  std::vector<std::unique_ptr<mgos::hap::Accessory>> *accs,
                  HAPAccessoryServerRef *svr, bool to_pri_acc);

}  // namespace hap
}  // namespace shelly
