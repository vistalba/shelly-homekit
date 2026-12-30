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

#include "shelly_init_common.hpp"
#include "shelly_pm_bl0942.hpp"

namespace shelly {

static inline void AddBL0942(std::vector<std::unique_ptr<PowerMeter>> *pms,
                             int tx_pin, int rx_pin) {
  struct bl0942_cfg cfg = {
      .voltage_scale = (73989 / (1.218 * 4)),
      .current_scale = (305978 / (1.218)),
      .apower_scale = (3537 / (1.218 * 1.218 * 4)),
      .aenergy_scale = ((3537 / (1.218 * 1.218 * 4)) * 3600 / (1638.4 * 256))};

  mgos_config_factory *c = &(mgos_sys_config.factory);
  if (c->calib.done) {
    mgos_config_scales *g = &c->calib.scales0;
    cfg.voltage_scale = g->voltage_scale / 500;
    cfg.current_scale = g->current_scale / 2;
    cfg.apower_scale = 1e11 / g->apower_scale;
    cfg.aenergy_scale = 1e11 / g->aenergy_scale;
  }

  AddPM(pms, new BL0942PowerMeter(1, tx_pin, rx_pin, 1, 1, cfg));
}

}  // namespace shelly
