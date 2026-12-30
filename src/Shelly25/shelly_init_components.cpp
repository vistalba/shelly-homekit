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
#include "shelly_init_switch.hpp"

namespace shelly {

void CreateComponents(std::vector<std::unique_ptr<Component>> *comps,
                      std::vector<std::unique_ptr<mgos::hap::Accessory>> *accs,
                      HAPAccessoryServerRef *svr) {
  if (mgos_sys_config_get_shelly_mode() == (int) Mode::kRollerShutter) {
    hap::CreateHAPWC(1, FindInput(1), FindInput(2), FindOutput(1),
                     FindOutput(2), FindPM(1), FindPM(2),
                     mgos_sys_config_get_wc1(), mgos_sys_config_get_in1(),
                     mgos_sys_config_get_in2(), comps, accs, svr);
    return;
  }
  CreateSwitchesOrGDOCompat(comps, accs, svr);
}

}  // namespace shelly
