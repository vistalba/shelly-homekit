// Stand-ins for the parts of Mongoose OS that shelly_wifi_config_impl.cpp uses, with a simulated WiFi and clock.
#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>

#define LOG(l, x)
#define CS_P_ESP8266 1
#define CS_P_ESP32 2
#define CS_PLATFORM CS_P_ESP8266

struct mgos_config_wifi_ap {
  bool enable, keep_enabled;
  const char *ssid, *pass;
};
struct mgos_config_wifi_sta {
  bool enable;
  const char *ssid, *pass, *ip, *netmask, *gw, *nameserver;
};
struct mgos_config_wifi {
  mgos_config_wifi_ap ap;
  mgos_config_wifi_sta sta, sta1;
  int sta_ps_mode;
};
extern struct mgos_config {
  mgos_config_wifi wifi;
  const char *name;
} mgos_sys_config;
void mgos_config_wifi_ap_set_defaults(mgos_config_wifi_ap *c);
void mgos_config_wifi_sta_set_defaults(mgos_config_wifi_sta *c);
void mgos_config_wifi_set_defaults(mgos_config_wifi *c);
void mgos_config_wifi_copy(const mgos_config_wifi *from, mgos_config_wifi *to);
static inline void mgos_config_wifi_ap_free(mgos_config_wifi_ap *) {
}
static inline void mgos_config_wifi_sta_free(mgos_config_wifi_sta *) {
}
static inline void mgos_config_wifi_free(mgos_config_wifi *) {
}
void mgos_conf_set_str(const char **to, const char *s);
#define GET(type, name, expr) \
  static inline type mgos_sys_config_get_##name() { return expr; }
GET(bool, wifi_ap_keep_enabled, mgos_sys_config.wifi.ap.keep_enabled)
GET(const char *, shelly_name, mgos_sys_config.name)
GET(bool, wifi_ap_enable, mgos_sys_config.wifi.ap.enable)
GET(const char *, wifi_ap_ssid, mgos_sys_config.wifi.ap.ssid)
GET(const char *, wifi_ap_pass, mgos_sys_config.wifi.ap.pass)
GET(const char *, wifi_ap_ip, "192.168.33.1")
GET(int, wifi_sta_ps_mode, mgos_sys_config.wifi.sta_ps_mode)
GET(int, wifi_sta_connect_timeout, 15)
GET(int, shelly_wifi_ap_timeout, AP_TIMEOUT)
static inline void mgos_sys_config_set_wifi_sta_ps_mode(int m) {
  mgos_sys_config.wifi.sta_ps_mode = m;
}
static inline const char *mgos_config_get_default_wifi_ap_ssid() {
  return "shelly1-??????";
}
static inline const char *mgos_config_get_default_wifi_ap_pass() {
  return AP_PASS;
}
bool mgos_sys_config_save(const struct mgos_config *, bool, char **);
void mgos_expand_mac_address_placeholders(char *);

double mgos_uptime();
enum { MGOS_WIFI_EV_BASE, MGOS_WIFI_EV_STA_CONNECTING };
static inline void mgos_event_add_group_handler(int, void (*)(int, void *, void *), void *) {
}
enum { MGOS_WIFI_DISCONNECTED, MGOS_WIFI_IP_ACQUIRED };
int mgos_wifi_get_status();
bool mgos_wifi_connect();
bool mgos_wifi_disconnect();
void mgos_wifi_sta_clear_cfgs();
bool mgos_wifi_sta_add_cfg(const mgos_config_wifi_sta *c);
static inline bool mgos_wifi_setup_sta(const mgos_config_wifi_sta *) {
  return true;
}
bool mgos_wifi_setup_ap(const mgos_config_wifi_ap *c);
bool mgos_wifi_validate_ap_cfg(const mgos_config_wifi_ap *c, char **msg);
static inline bool mgos_wifi_validate_sta_cfg(const mgos_config_wifi_sta *, char **) {
  return true;
}
static inline int mgos_wifi_sta_get_rssi() {
  return -50;
}
static inline char *mgos_wifi_get_connected_ssid() {
  return nullptr;
}
enum { MGOS_NET_IF_TYPE_WIFI, MGOS_NET_IF_WIFI_STA };
struct mgos_net_ip_info {
  int ip;
};
static inline bool mgos_net_get_ip_info(int, int, mgos_net_ip_info *) {
  return false;
}
static inline void mgos_net_ip_to_str(int *, char *) {
}
enum { STATION_IF, SOFTAP_IF };
static inline void wifi_get_macaddr(int, uint8_t *) {
}
enum { MGOS_TIMER_REPEAT = 1, MGOS_TIMER_RUN_NOW = 2 };
struct mg_rpc_request_info;

namespace mgos {
void InvokeCB(std::function<void()> cb);
struct Timer {
  Timer(std::function<void()> cb);
  void Reset(int, int) {
  }
};
struct Status {
  bool ok_ = true;
  std::string msg;
  bool ok() const {
    return ok_;
  }
  static Status OK() {
    return Status();
  }
};
template <class T>
struct StatusOr {};
#define STATUS_INVALID_ARGUMENT 3
template <class... A>
Status Errorf(int, const char *, const A &...) {
  return Status{false, ""};
}
template <class... A>
Status Annotatef(const Status &st, const A &...) {
  return st;
}
std::string SPrintf(const char *fmt, ...);
template <class... A>
std::string JSONPrintStringf(const char *, const A &...) {
  return "";
}
}  // namespace mgos
