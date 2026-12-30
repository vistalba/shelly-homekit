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

#include "shelly_cct_controller.hpp"
#include "shelly_hap_adaptive_lighting.hpp"
#include "shelly_init_light.hpp"

namespace shelly {

void CreatePeripherals(std::vector<std::unique_ptr<Input>> *inputs,
                       std::vector<std::unique_ptr<Output>> *outputs,
                       std::vector<std::unique_ptr<PowerMeter>> *pms,
                       std::unique_ptr<TempSensor> *sys_temp) {
  outputs->emplace_back(new OutputPin(1, 5, 1));
  outputs->emplace_back(new OutputPin(2, 4, 1));
  (void) inputs;
  (void) pms;
  (void) sys_temp;
}

void CreateComponents(std::vector<std::unique_ptr<Component>> *comps,
                      std::vector<std::unique_ptr<mgos::hap::Accessory>> *accs,
                      HAPAccessoryServerRef *svr UNUSED_ARG) {
  auto *cfg = (struct mgos_config_lb *) mgos_sys_config_get_lb1();
  auto light =
      CreateBulb(new CCTController(cfg, FindOutput(1), FindOutput(2)), cfg);
  if (light == nullptr) return;
  // Use adaptive lightning when possible (CCT)
  std::unique_ptr<hap::AdaptiveLighting> adaptive_light(
      new hap::AdaptiveLighting(light.get(), cfg));
  if (adaptive_light->Init().ok()) {
    light->SetAdaptiveLight(std::move(adaptive_light));
  }
  AddLightToPrimaryAccessory(light.get(), accs);
  comps->push_back(std::move(light));
}

}  // namespace shelly
