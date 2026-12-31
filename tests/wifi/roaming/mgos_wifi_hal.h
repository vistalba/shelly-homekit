#pragma once
#include "mgos_wifi.h"

struct mgos_wifi_dev_event_info {
  enum mgos_wifi_event ev;
};
bool mgos_wifi_dev_sta_setup(const struct mgos_config_wifi_sta *cfg);
bool mgos_wifi_dev_sta_connect(void);
bool mgos_wifi_dev_sta_disconnect(void);
void mgos_wifi_dev_event_cb(const struct mgos_wifi_dev_event_info *dei);
