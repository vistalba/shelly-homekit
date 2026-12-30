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

#include "shelly_init_addon.hpp"
#include "shelly_init_switch.hpp"
#include "shelly_noisy_input_pin.hpp"

namespace shelly {

void CreatePeripherals(std::vector<std::unique_ptr<Input>> *inputs,
                       std::vector<std::unique_ptr<Output>> *outputs,
                       std::vector<std::unique_ptr<PowerMeter>> *pms,
                       std::unique_ptr<TempSensor> *sys_temp) {
  outputs->emplace_back(new OutputPin(1, RELAY1_GPIO, 1));
  outputs->emplace_back(new OutputPin(2, RELAY2_GPIO, 1));
#ifdef SWITCH_NOISY
  AddResetInput<NoisyInputPin>(inputs, 1, SWITCH1_GPIO, LED_GPIO);
  AddInput<NoisyInputPin>(inputs, 2, SWITCH2_GPIO);
#else
  AddResetInput(inputs, 1, SWITCH1_GPIO, LED_GPIO);
  AddInput(inputs, 2, SWITCH2_GPIO);
#endif
  DiscoverSensors(SENSOR_GPIO, SENSOR_GPIO);
  InitSysLED(LED_GPIO, LED_ON);
  InitSysBtn(BTN_GPIO, BTN_DOWN);
  (void) pms;
  (void) sys_temp;
}

void CreateComponents(std::vector<std::unique_ptr<Component>> *comps,
                      std::vector<std::unique_ptr<mgos::hap::Accessory>> *accs,
                      HAPAccessoryServerRef *svr) {
  CreateSwitchesOrGDO(comps, accs, svr);
  CreateAddonSensors(comps, accs, svr);
}

}  // namespace shelly
