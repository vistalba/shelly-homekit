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

#include <algorithm>

#include "shelly_hap_garage_door_opener.hpp"
#include "shelly_main.hpp"

namespace shelly {

// One relay: switch or garage door.
static inline void CreateSwitchOrGDO(
    std::vector<std::unique_ptr<Component>> *comps,
    std::vector<std::unique_ptr<mgos::hap::Accessory>> *accs,
    HAPAccessoryServerRef *svr, bool to_pri_acc) {
  if (mgos_sys_config_get_shelly_mode() == (int) Mode::kGarageDoor) {
    hap::CreateHAPGDO(1, FindInput(1), FindInput(2), FindOutput(1),
                      FindOutput(1), mgos_sys_config_get_gdo1(), comps, accs,
                      svr, true /* single accessory */);
  } else {
    CreateHAPSwitch(1, mgos_sys_config_get_sw1(), mgos_sys_config_get_in1(),
                    comps, accs, svr, to_pri_acc);
  }
}

#ifdef MGOS_CONFIG_HAVE_SW2

// Two relays: two switches or garage door.
static inline void CreateSwitchesOrGDO(
    std::vector<std::unique_ptr<Component>> *comps,
    std::vector<std::unique_ptr<mgos::hap::Accessory>> *accs,
    HAPAccessoryServerRef *svr) {
  if (mgos_sys_config_get_shelly_mode() == (int) Mode::kGarageDoor) {
    hap::CreateHAPGDO(1, FindInput(1), FindInput(2), FindOutput(1),
                      FindOutput(2), mgos_sys_config_get_gdo1(), comps, accs,
                      svr, true /* single accessory */);
  } else {
    CreateHAPSwitch(1, mgos_sys_config_get_sw1(), mgos_sys_config_get_in1(),
                    comps, accs, svr, false /* to_pri_acc */);
    CreateHAPSwitch(2, mgos_sys_config_get_sw2(), mgos_sys_config_get_in2(),
                    comps, accs, svr, false /* to_pri_acc */);
  }
}

// Same for models that existed before version 2.1.
static inline void CreateSwitchesOrGDOCompat(
    std::vector<std::unique_ptr<Component>> *comps,
    std::vector<std::unique_ptr<mgos::hap::Accessory>> *accs,
    HAPAccessoryServerRef *svr) {
  // Use legacy layout if upgraded from an older version (pre-2.1).
  // However, presence of detached inputs overrides it.
  bool compat_20 =
      (mgos_sys_config_get_shelly_mode() != (int) Mode::kGarageDoor &&
       mgos_sys_config_get_shelly_legacy_hap_layout() &&
       mgos_sys_config_get_sw1_in_mode() != (int) InMode::kDetached &&
       mgos_sys_config_get_sw2_in_mode() != (int) InMode::kDetached);
  if (!compat_20) {
    CreateSwitchesOrGDO(comps, accs, svr);
    return;
  }
  CreateHAPSwitch(2, mgos_sys_config_get_sw2(), mgos_sys_config_get_in2(),
                  comps, accs, svr, true /* to_pri_acc */);
  CreateHAPSwitch(1, mgos_sys_config_get_sw1(), mgos_sys_config_get_in1(),
                  comps, accs, svr, true /* to_pri_acc */);
  std::reverse(comps->begin(), comps->end());
}

#endif  // MGOS_CONFIG_HAVE_SW2

}  // namespace shelly
