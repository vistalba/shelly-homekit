/*
 * Copyright (c) 2014-2018 Cesanta Software Limited
 * All rights reserved
 *
 * Licensed under the Apache License, Version 2.0 (the ""License"");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an ""AS IS"" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <stdbool.h>

#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"

#include "common/cs_dbg.h"

#include "mgos_adc.h"

/* Pins 0 - 4 are channels of ADC1. ADC2 does not work reliably, see errata. */
#define NUM_CHANNELS 5

static adc_oneshot_unit_handle_t s_unit = NULL;
static adc_cali_handle_t s_cali[NUM_CHANNELS];

bool mgos_adc_enable(int pin) {
  esp_err_t err;
  if (pin < 0 || pin >= NUM_CHANNELS) return false;
  if (s_unit == NULL) {
    adc_oneshot_unit_init_cfg_t ucfg = {.unit_id = ADC_UNIT_1};
    err = adc_oneshot_new_unit(&ucfg, &s_unit);
    if (err != ESP_OK) {
      LOG(LL_ERROR, ("ADC init failed: %d", err));
      s_unit = NULL;
      return false;
    }
  }
  adc_oneshot_chan_cfg_t ccfg = {
      .atten = ADC_ATTEN_DB_12,
      .bitwidth = ADC_BITWIDTH_12,
  };
  err = adc_oneshot_config_channel(s_unit, (adc_channel_t) pin, &ccfg);
  if (err != ESP_OK) {
    LOG(LL_ERROR, ("ADC pin %d config failed: %d", pin, err));
    return false;
  }
  if (s_cali[pin] == NULL) {
    adc_cali_curve_fitting_config_t cfg = {
        .unit_id = ADC_UNIT_1,
        .chan = (adc_channel_t) pin,
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };
    /* This is only required for reading voltage. */
    err = adc_cali_create_scheme_curve_fitting(&cfg, &s_cali[pin]);
    if (err != ESP_OK) {
      LOG(LL_ERROR, ("ADC pin %d calibration failed: %d", pin, err));
      s_cali[pin] = NULL;
    }
  }
  return true;
}

int mgos_adc_read(int pin) {
  int raw = 0;
  if (pin < 0 || pin >= NUM_CHANNELS || s_unit == NULL) return -1;
#ifdef MGOS_QEMU /* ADC is not emulated, conversion never completes. */
  return 1000;
#endif
  if (adc_oneshot_read(s_unit, (adc_channel_t) pin, &raw) != ESP_OK) return -1;
  return raw;
}

int mgos_adc_read_voltage(int pin) {
  int raw = mgos_adc_read(pin), voltage = 0;
  if (raw < 0 || s_cali[pin] == NULL) return -1;
  if (adc_cali_raw_to_voltage(s_cali[pin], raw, &voltage) != ESP_OK) return -1;
  return voltage;
}

bool mgos_adc_init(void) {
  return true;
}
