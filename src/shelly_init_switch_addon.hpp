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

#include "shelly_init_addon.hpp"
#include "shelly_init_switch.hpp"

namespace shelly {

// One relay and an add-on with sensors or an input (2).
static inline void CreateSwitchOrGDOWithAddon(
    std::vector<std::unique_ptr<Component>> *comps,
    std::vector<std::unique_ptr<mgos::hap::Accessory>> *accs,
    HAPAccessoryServerRef *svr) {
  bool gdo_mode = mgos_sys_config_get_shelly_mode() == (int) Mode::kGarageDoor;
  bool addon_input = !gdo_mode && (FindInput(2) != nullptr);
  bool single_accessory =
      s_sensors.empty() && !addon_input &&
      (mgos_sys_config_get_sw1_in_mode() != (int) InMode::kDetached);
  CreateSwitchOrGDO(comps, accs, svr, single_accessory);
  CreateAddonSensors(comps, accs, svr);
  if (addon_input) {
    hap::CreateHAPInput(2, mgos_sys_config_get_in2(), comps, accs, svr);
  }
}

}  // namespace shelly
