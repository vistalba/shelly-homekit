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

#include "esp32/esp32_adc.h"

#include <stdbool.h>

#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"

#include "common/cs_dbg.h"
#include "common/platform.h"

#include "mgos_adc.h"
#include "mgos_sys_config.h"

static int s_vref = 1100;
static adc_bitwidth_t s_width = ADC_BITWIDTH_12;
static adc_oneshot_unit_handle_t s_unit = NULL;

struct esp32_adc_channel_info {
  int pin;
  adc_channel_t ch;
  adc_atten_t atten;
  adc_cali_handle_t cali;
};

static struct esp32_adc_channel_info s_chans[8] = {
    {.pin = 36, .ch = ADC_CHANNEL_0, .atten = ADC_ATTEN_DB_12},
    {.pin = 37, .ch = ADC_CHANNEL_1, .atten = ADC_ATTEN_DB_12},
    {.pin = 38, .ch = ADC_CHANNEL_2, .atten = ADC_ATTEN_DB_12},
    {.pin = 39, .ch = ADC_CHANNEL_3, .atten = ADC_ATTEN_DB_12},
    {.pin = 32, .ch = ADC_CHANNEL_4, .atten = ADC_ATTEN_DB_12},
    {.pin = 33, .ch = ADC_CHANNEL_5, .atten = ADC_ATTEN_DB_12},
    {.pin = 34, .ch = ADC_CHANNEL_6, .atten = ADC_ATTEN_DB_12},
    {.pin = 35, .ch = ADC_CHANNEL_7, .atten = ADC_ATTEN_DB_12},
};

static struct esp32_adc_channel_info *esp32_adc_get_channel_info(int pin) {
  for (int i = 0; i < ARRAY_SIZE(s_chans); i++) {
    if (s_chans[i].pin == pin) return &s_chans[i];
  }
  return NULL;
}

static bool esp32_update_channel_settings(struct esp32_adc_channel_info *ci) {
  esp_err_t err;
  if (s_unit == NULL) {
    /* There is one instance of the unit, shared by all the channels. */
    adc_oneshot_unit_init_cfg_t ucfg = {.unit_id = ADC_UNIT_1};
    err = adc_oneshot_new_unit(&ucfg, &s_unit);
    if (err != ESP_OK) {
      LOG(LL_ERROR, ("ADC init failed: %d", err));
      s_unit = NULL;
      return false;
    }
  }
  adc_oneshot_chan_cfg_t ccfg = {.atten = ci->atten, .bitwidth = s_width};
  err = adc_oneshot_config_channel(s_unit, ci->ch, &ccfg);
  if (err != ESP_OK) {
    LOG(LL_ERROR, ("ADC pin %d config failed: %d", ci->pin, err));
    return false;
  }
  if (ci->cali != NULL) {
    adc_cali_delete_scheme_line_fitting(ci->cali);
    ci->cali = NULL;
  }
  adc_cali_line_fitting_config_t cfg = {
      .unit_id = ADC_UNIT_1,
      .atten = ci->atten,
      .bitwidth = s_width,
      .default_vref = s_vref,
  };
  /* This is only required for reading voltage. */
  err = adc_cali_create_scheme_line_fitting(&cfg, &ci->cali);
  if (err != ESP_OK) {
    LOG(LL_ERROR, ("ADC pin %d calibration failed: %d", ci->pin, err));
    ci->cali = NULL;
  }
  return true;
}

bool esp32_set_channel_attenuation(int pin, int atten) {
  struct esp32_adc_channel_info *ci = esp32_adc_get_channel_info(pin);
  if (ci == NULL) return false;

  ci->atten = (adc_atten_t) atten;
  return esp32_update_channel_settings(ci);
}

bool mgos_adc_enable(int pin) {
  struct esp32_adc_channel_info *ci = esp32_adc_get_channel_info(pin);
  if (ci == NULL) return false;

  return esp32_update_channel_settings(ci);
}

int mgos_adc_read(int pin) {
  struct esp32_adc_channel_info *ci = esp32_adc_get_channel_info(pin);
  int raw = 0;
  if (ci == NULL || s_unit == NULL) return -1;
#ifdef MGOS_QEMU /* ADC is not emulated, conversion never completes. */
  return 1000;
#endif
  if (adc_oneshot_read(s_unit, ci->ch, &raw) != ESP_OK) return -1;
  return raw;
}

int mgos_adc_read_voltage(int pin) {
  struct esp32_adc_channel_info *ci = esp32_adc_get_channel_info(pin);
  int raw = mgos_adc_read(pin), voltage = 0;
  if (raw < 0 || ci->cali == NULL) return -1;
  if (adc_cali_raw_to_voltage(ci->cali, raw, &voltage) != ESP_OK) return -1;
  return voltage;
}

void esp32_adc_set_vref(int vref_mv) {
  s_vref = vref_mv;
}

/* 0 - 9 bits, 3 - 12 bits. */
void esp32_adc_set_width(int width) {
  if (width < 0 || width > 3) return;
  s_width = (adc_bitwidth_t) (ADC_BITWIDTH_9 + width);
  for (size_t i = 0; i < sizeof(s_chans) / sizeof(*s_chans); i++) {
    if (s_chans[i].cali != NULL) esp32_update_channel_settings(&s_chans[i]);
  }
}

bool mgos_adc_init(void) {
  if (mgos_sys_config_get_sys_esp32_adc_vref() > 0) {
    esp32_adc_set_vref(mgos_sys_config_get_sys_esp32_adc_vref());
  }
  esp32_adc_set_width(mgos_sys_config_get_sys_esp32_adc_width());
  return true;
}
