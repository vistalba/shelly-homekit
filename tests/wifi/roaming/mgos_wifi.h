#pragma once
#include "mgos.h"

enum mgos_wifi_event {
  MGOS_WIFI_EV_STA_DISCONNECTED = 1,
  MGOS_WIFI_EV_STA_CONNECTING,
  MGOS_WIFI_EV_STA_CONNECTED,
  MGOS_WIFI_EV_STA_IP_ACQUIRED,
};
struct mgos_wifi_sta_connected_arg {
  uint8_t bssid[6];
  int channel, rssi;
};
struct mgos_wifi_sta_disconnected_arg {
  int reason;
};
enum mgos_wifi_status { MGOS_WIFI_DISCONNECTED, MGOS_WIFI_CONNECTING, MGOS_WIFI_CONNECTED, MGOS_WIFI_IP_ACQUIRED };
enum mgos_wifi_auth_mode {
  MGOS_WIFI_AUTH_MODE_OPEN,
  MGOS_WIFI_AUTH_MODE_WEP,
  MGOS_WIFI_AUTH_MODE_WPA_PSK,
  MGOS_WIFI_AUTH_MODE_WPA2_PSK,
  MGOS_WIFI_AUTH_MODE_WPA_WPA2_PSK,
  MGOS_WIFI_AUTH_MODE_WPA2_ENTERPRISE,
  MGOS_WIFI_AUTH_MODE_WPA3_PSK,
  MGOS_WIFI_AUTH_MODE_WPA2_WPA3_PSK,
};
struct mgos_wifi_scan_result {
  char ssid[33];
  uint8_t bssid[6];
  enum mgos_wifi_auth_mode auth_mode;
  int channel, rssi;
};
typedef void (*mgos_wifi_scan_cb_t)(int num_res, struct mgos_wifi_scan_result *res, void *arg);
void mgos_wifi_scan(mgos_wifi_scan_cb_t cb, void *arg);
int mgos_wifi_sta_get_rssi(void);
bool mgos_wifi_validate_sta_cfg(const struct mgos_config_wifi_sta *cfg, char **msg);
bool mgos_wifi_connect(void);
bool mgos_wifi_disconnect(void);
enum mgos_wifi_status mgos_wifi_get_status(void);
char *mgos_wifi_get_connected_ssid(void);
