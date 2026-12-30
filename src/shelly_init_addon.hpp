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

#include "shelly_dht_sensor.hpp"
#include "shelly_hap_input.hpp"
#include "shelly_init_common.hpp"
#include "shelly_sys_led_btn.hpp"
#include "shelly_temp_sensor_ow.hpp"

namespace shelly {

static std::unique_ptr<Onewire> s_onewire;
static std::vector<std::unique_ptr<TempSensor>> s_sensors;

static inline void DiscoverSensors(int pin_in, int pin_out) {
  s_onewire.reset(new Onewire(pin_in, pin_out));
  s_sensors = s_onewire->DiscoverAll();
  if (s_sensors.empty()) {
    s_onewire.reset();
    s_sensors = DiscoverDHTSensors(pin_in, pin_out);
  }
}

// Add-on for Gen 1. Returns false if there is none.
static inline bool InitAddon(std::vector<std::unique_ptr<Input>> *inputs,
                             int pin_in, int pin_out) {
  if (!DetectAddon(pin_in, pin_out)) return false;
  DiscoverSensors(pin_in, pin_out);
  if (s_sensors.empty()) {
    // No sensors detected, we assume to use addon as input for switch or
    // closed/open sensor
    AddInput(inputs, 2, pin_in, 0);
  }
  return true;
}

// Add-on for Plus and newer. Sys LED and UART share its pins and are only used
// if there is none. The digital input can be absent (-1).
static inline void InitPlusAddonOrLED(
    std::vector<std::unique_ptr<Input>> *inputs, int pin_in, int pin_out,
    int digital_id, int digital_pin) {
  if (DetectAddon(pin_in, pin_out)) {
    DiscoverSensors(pin_in, pin_out);
    if (digital_pin != -1) AddInput(inputs, digital_id, digital_pin, 0);
  } else {
    RestoreUART();
    InitSysLED(LED_GPIO, LED_ON);
  }
}

static inline void CreateAddonSensors(
    std::vector<std::unique_ptr<Component>> *comps,
    std::vector<std::unique_ptr<mgos::hap::Accessory>> *accs,
    HAPAccessoryServerRef *svr) {
  if (!s_sensors.empty()) {
    CreateHAPSensors(&s_sensors, comps, accs, svr);
  }
}

}  // namespace shelly
