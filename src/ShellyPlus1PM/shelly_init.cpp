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

#include "shelly_init_switch_addon.hpp"
#include "shelly_temp_sensor_ntc.hpp"

#ifdef UART_TX_GPIO
#include "shelly_init_bl0942.hpp"
#else
#include "shelly_pm_bl0937.hpp"
#endif

namespace shelly {

void CreatePeripherals(std::vector<std::unique_ptr<Input>> *inputs,
                       std::vector<std::unique_ptr<Output>> *outputs,
                       std::vector<std::unique_ptr<PowerMeter>> *pms,
                       std::unique_ptr<TempSensor> *sys_temp) {
  outputs->emplace_back(new OutputPin(1, RELAY1_GPIO, 1));
  AddResetInput(inputs, 1, SWITCH1_GPIO, LED_GPIO);
#ifdef UART_TX_GPIO
  AddBL0942(pms, UART_TX_GPIO, UART_RX_GPIO);
#else
  AddPM(pms, new BL0937PowerMeter(1, 5 /* CF */, 18 /* CF1 */, 23 /* SEL */, 2,
                                  mgos_sys_config_get_bl0937_0_apower_scale()));
#endif
  sys_temp->reset(new TempSensorSDNT1608X103F3950(ADC_GPIO, 3.3f, 10000.0f));
  InitPlusAddonOrLED(inputs, ADDON_IN_GPIO, ADDON_OUT_GPIO, 2, ADDON_DIG_GPIO);
  InitSysBtn(BTN_GPIO, BTN_DOWN);
}

void CreateComponents(std::vector<std::unique_ptr<Component>> *comps,
                      std::vector<std::unique_ptr<mgos::hap::Accessory>> *accs,
                      HAPAccessoryServerRef *svr) {
  CreateSwitchOrGDOWithAddon(comps, accs, svr);
}

}  // namespace shelly
