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

// Parts that shelly_init.cpp of several models have in common.
// These are headers because the settings (and libraries) are different for each
// model. Pins are always given by the model.
// tests/models checks that all models still use the same pins.

#include "shelly_input_pin.hpp"
#include "shelly_main.hpp"

namespace shelly {

// Input that is active when high (or low) and has no reset sequence.
template <class T = InputPin>
void AddInput(std::vector<std::unique_ptr<Input>> *inputs, int id, int pin,
              int on_value = 1) {
  auto *in = new T(id, pin, on_value, MGOS_GPIO_PULL_NONE, false);
  in->Init();
  inputs->emplace_back(in);
}

// Input that also resets the device, confirmed by blinking (or clicking) of
// led_pin.
template <class T = InputPin>
void AddResetInput(std::vector<std::unique_ptr<Input>> *inputs, int id, int pin,
                   int led_pin) {
  auto *in = new T(id, pin, 1, MGOS_GPIO_PULL_NONE, true);
  in->AddHandler(std::bind(&HandleInputResetSequence, in, led_pin, _1, _2));
  in->Init();
  inputs->emplace_back(in);
}

static inline void AddPM(std::vector<std::unique_ptr<PowerMeter>> *pms,
                         PowerMeter *new_pm) {
  std::unique_ptr<PowerMeter> pm(new_pm);
  const Status &st = pm->Init();
  if (st.ok()) {
    pms->emplace_back(std::move(pm));
  } else {
    const std::string &s = st.ToString();
    LOG(LL_ERROR, ("PM init failed: %s", s.c_str()));
  }
}

}  // namespace shelly
