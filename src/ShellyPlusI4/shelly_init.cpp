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
#include "shelly_noisy_input_pin.hpp"
#include "shelly_temp_sensor_ntc.hpp"

namespace shelly {

void CreatePeripherals(std::vector<std::unique_ptr<Input>> *inputs,
                       std::vector<std::unique_ptr<Output>> *outputs,
                       std::vector<std::unique_ptr<PowerMeter>> *pms,
                       std::unique_ptr<TempSensor> *sys_temp) {
  AddResetInput(inputs, 1, SWITCH1_GPIO, LED_GPIO);
  AddInput<NoisyInputPin>(inputs, 2, SWITCH2_GPIO);
  AddInput<NoisyInputPin>(inputs, 3, SWITCH3_GPIO);
  AddInput<NoisyInputPin>(inputs, 4, SWITCH4_GPIO);
  sys_temp->reset(new TempSensorSDNT1608X103F3950(ADC_GPIO, 3.3f, 10000.0f));
  // Digital input of the add-on is not used.
  InitPlusAddonOrLED(inputs, ADDON_IN_GPIO, ADDON_OUT_GPIO, 0, -1);
  InitSysBtn(BTN_GPIO, BTN_DOWN);
  (void) outputs;
  (void) pms;
}

void CreateComponents(std::vector<std::unique_ptr<Component>> *comps,
                      std::vector<std::unique_ptr<mgos::hap::Accessory>> *accs,
                      HAPAccessoryServerRef *svr) {
  hap::CreateHAPInput(1, mgos_sys_config_get_in1(), comps, accs, svr);
  hap::CreateHAPInput(2, mgos_sys_config_get_in2(), comps, accs, svr);
  hap::CreateHAPInput(3, mgos_sys_config_get_in3(), comps, accs, svr);
  hap::CreateHAPInput(4, mgos_sys_config_get_in4(), comps, accs, svr);
  CreateAddonSensors(comps, accs, svr);
}

}  // namespace shelly
