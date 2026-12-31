// Tests when the hotspot (access point) of a device is on, with a simulated clock.
// Usage: tests/wifi/run.sh
#include <cstdarg>
#include <cstdio>
#include <list>
#include <vector>

#include "mgos.hpp"
#include "shelly_wifi_config.hpp"

struct mgos_config mgos_sys_config;
static double s_now;
static std::vector<std::function<void()>> s_timers, s_calls;
static bool s_connected, s_network = true;  // s_network: WiFi of the user can be reached.
static bool s_ap;                           // State of the hardware.
static std::string s_ap_pass, s_ap_ssid;
static std::vector<std::string> s_sta;
static std::string s_ssid, s_ntp;  // Connected network, time server that is in use.
static std::string s_reachable = "home";
static std::function<void(int)> s_wifi_event;
void mgos_event_add_group_handler(int, void (*cb)(int, void *, void *), void *arg) {
  s_wifi_event = [cb, arg](int ev) { cb(ev, nullptr, arg); };
}
char *mgos_wifi_get_connected_ssid() {
  return s_connected ? strdup(s_ssid.c_str()) : nullptr;
}
void mgos_sntp_set_server(const char *s) {
  s_ntp = s;
}
const char *mgos_sntp_get_server() {
  return s_ntp.empty() ? "pool.ntp.org" : s_ntp.c_str();
}

double mgos_uptime() {
  return s_now;
}
void mgos_conf_set_str(const char **to, const char *s) {
  static std::list<std::string> strings;
  strings.push_back(s);
  *to = strings.back().c_str();
}
void mgos_config_wifi_ap_set_defaults(mgos_config_wifi_ap *c) {
  *c = {true, false, "shelly1-??????", AP_PASS};
}
void mgos_config_wifi_sta_set_defaults(mgos_config_wifi_sta *c) {
  *c = {};
}
void mgos_config_wifi_set_defaults(mgos_config_wifi *c) {
  *c = {};
  mgos_config_wifi_ap_set_defaults(&c->ap);
  c->sta_roam_rssi_thr = -80;
}
void mgos_config_wifi_copy(const mgos_config_wifi *from, mgos_config_wifi *to) {
  *to = *from;
}
bool mgos_sys_config_save(const struct mgos_config *, bool, char **) {
  return true;
}
void mgos_expand_mac_address_placeholders(char *s) {
  for (const char *m = "A1B2C3"; *s; s++)
    if (*s == '?') *s = *m++;
}
int mgos_wifi_get_status() {
  return s_connected ? MGOS_WIFI_IP_ACQUIRED : MGOS_WIFI_DISCONNECTED;
}
void mgos_wifi_sta_clear_cfgs() {
  s_sta.clear();
}
bool mgos_wifi_sta_add_cfg(const mgos_config_wifi_sta *c) {
  s_sta.push_back(c->ssid);
  return true;
}
bool mgos_wifi_connect() {
  for (auto &s : s_sta) {
    if (s_connected || !s_network || s != s_reachable) continue;
    s_connected = true;
    s_ssid = s;
    if (s_wifi_event) s_wifi_event(MGOS_WIFI_EV_STA_IP_ACQUIRED);
  }
  return true;
}
bool mgos_wifi_disconnect() {
  s_connected = false;
  return true;
}
// As in vendor/libs/wifi/src/mgos_wifi.c.
bool mgos_wifi_validate_ap_cfg(const mgos_config_wifi_ap *c, char **) {
  if (!c->enable) return true;
  size_t s = strlen(c->ssid), p = strlen(c->pass);
  return s > 0 && s < 32 && (p == 0 || (p >= 8 && p < 64));
}
bool mgos_wifi_setup_ap(const mgos_config_wifi_ap *c) {
  if (!mgos_wifi_validate_ap_cfg(c, nullptr)) return false;
  s_ap = c->enable;
  s_ap_ssid = c->ssid;
  s_ap_pass = c->pass;
  return true;
}
namespace mgos {
void InvokeCB(std::function<void()> cb) {
  s_calls.push_back(cb);
}
Timer::Timer(std::function<void()> cb) {
  s_timers.assign(1, cb);
}
std::string SPrintf(const char *, ...) {
  return "";
}
}  // namespace mgos

using namespace shelly;
static int s_failed;
#define CHECK(x) \
  do {           \
    bool ok = (x); \
    printf("  %s %s (%.0f s)\n", ok ? "PASS" : "FAIL", #x, s_now); \
    s_failed += !ok; \
  } while (0)

static void Boot() {
  s_now = 0;
  s_calls.clear();
  auto &w = mgos_sys_config.wifi;
  s_ap = false;
  // What Mongoose OS does.
  mgos_wifi_setup_ap(&w.ap);
  mgos_wifi_sta_clear_cfgs();
  if (w.sta.enable) mgos_wifi_sta_add_cfg(&w.sta);
  if (w.sta1.enable) mgos_wifi_sta_add_cfg(&w.sta1);
  s_connected = false;
  s_ntp = "";
  s_wifi_event = nullptr;
  InitWifiConfigManager();
  mgos_wifi_connect();
  StartWifiConfigManager();
}
static void Factory() {
  mgos_config_wifi_set_defaults(&mgos_sys_config.wifi);
  mgos_sys_config.sntp_server = "pool.ntp.org";
  mgos_sys_config.sntp_dhcp = true;
  s_network = true;
  Boot();
}
static void Pass(int seconds, const char *client = nullptr) {
  for (int i = 0; i < seconds; i++) {
    s_now++;
    if (client) ReportClientRequest(client);
    for (auto &t : s_timers) t();
    while (!s_calls.empty()) {
      auto c = s_calls;
      s_calls.clear();
      for (auto &f : c) f();
    }
  }
}
static bool Home(const char *ssid = "home") {
  WifiConfig c = GetWifiConfig();
  c.sta.enable = ssid[0] != 0;
  c.sta.ssid = ssid;
  c.sta.pass = "12345678";
  return SetWifiConfig(c).ok();
}
static bool SetPass(const char *pass) {
  WifiConfig c = GetWifiConfig();
  c.ap.pass = pass;
  return SetWifiConfig(c).ok();
}

int main() {
  printf("New device\n");
  Factory();
  Pass(5);
  CHECK(s_ap);
  CHECK(s_ap_pass == "shelly-homekit");
  CHECK(s_ap_ssid.compare(0, 8, "shelly1-") == 0);
  CHECK(GetWifiInfo().ap_default_pass);
  CHECK(GetWifiInfo().ap_running);
  Pass(885);
  CHECK(s_ap);
  Pass(15);
  CHECK(!s_ap);
  CHECK(!GetWifiInfo().ap_running);
  Pass(100000);
  CHECK(!s_ap);

  printf("Again after a restart\n");
  Boot();
  Pass(5);
  CHECK(s_ap);

  printf("Stays on while it is used\n");
  Pass(2000, "192.168.33.2:1234");
  CHECK(s_ap);
  Pass(890);
  CHECK(s_ap);
  Pass(20, "192.168.1.5:1234");
  CHECK(!s_ap);

  printf("Again after reset of the settings by the button\n");
  ResetWifiConfig();
  Pass(10);
  CHECK(s_ap);
  Pass(880);
  CHECK(s_ap);
  Pass(20);
  CHECK(!s_ap);

  printf("Set up WiFi\n");
  Factory();
  Pass(300, "192.168.33.2:1");
  CHECK(Home());
  Pass(10);
  CHECK(s_connected);
  Pass(100);
  CHECK(!s_ap);
  CHECK(GetWifiInfo().ap_default_pass);
  Boot();
  Pass(2000);
  CHECK(s_connected && !s_ap);

  printf("WiFi of the user is not available\n");
  s_network = false;
  Boot();
  Pass(2000);
  CHECK(!s_connected && !s_ap);

  printf("WiFi settings are removed much later\n");
  s_network = true;
  Boot();
  Pass(50000);
  ResetWifiConfig();
  Pass(10);
  CHECK(s_ap && !s_connected);
  Pass(880);
  CHECK(s_ap);
  Pass(20);
  CHECK(!s_ap);
  Boot();
  Pass(10);
  CHECK(Home());
  Pass(5000);
  CHECK(Home(""));
  Pass(10);
  CHECK(s_ap && !s_connected);

  printf("Wrong name of the network\n");
  Factory();
  Pass(10);
  CHECK(Home("other"));
  Pass(60);
  CHECK(s_ap);
  CHECK(!GetWifiConfig().sta.enable);

  printf("Own password\n");
  Factory();
  Pass(10);
  CHECK(!SetPass("short"));
  CHECK(SetPass("my own password"));
  Pass(2);
  CHECK(s_ap && s_ap_pass == "my own password");
  CHECK(!GetWifiInfo().ap_default_pass);
  Boot();
  Pass(5);
  CHECK(s_ap && s_ap_pass == "my own password");
  CHECK(!GetWifiInfo().ap_default_pass);
  CHECK(Home());
  Pass(200);
  CHECK(!SetPass("short"));
  CHECK(SetPass("another password"));
  Pass(5);
  Boot();
  Pass(60);
  CHECK(!s_ap && s_connected);
  CHECK(!strcmp(mgos_sys_config.wifi.ap.pass, "another password"));
  printf("Forgotten: first reset removes WiFi settings, second one the password\n");
  ResetWifiConfig();
  Pass(10);
  CHECK(s_ap && s_ap_pass == "another password");
  ResetWifiConfig();
  Pass(10);
  CHECK(s_ap && s_ap_pass == "shelly-homekit");
  CHECK(GetWifiInfo().ap_default_pass);

  printf("Hotspot has the name of the device\n");
  Factory();
  mgos_sys_config.name = "shelly1-??????";
  Pass(5);
  DeviceNameChanged("garage");
  mgos_sys_config.name = "garage";
  Pass(5);
  CHECK(s_ap_ssid.compare(0, 8, "shelly1-") == 0);  // Still used for the setup.
  CHECK(GetWifiConfig().ap.ssid == "garage");
  CHECK(Home());
  Pass(200);
  CHECK(!s_ap && s_connected);
  CHECK(!strcmp(mgos_sys_config.wifi.ap.ssid, "garage"));
  DeviceNameChanged("a-name-that-is-longer-than-a-network-can-be");
  Pass(10);
  CHECK(GetWifiConfig().ap.ssid == "a-name-that-is-longer-than-a-ne");
  DeviceNameChanged("door");
  mgos_sys_config.name = "door";
  Pass(10);
  CHECK(!s_ap && s_connected);
  ResetWifiConfig();
  Pass(10);
  CHECK(s_ap && s_ap_ssid == "door");
  ResetWifiConfig();
  Pass(10);
  CHECK(s_ap && s_ap_ssid == "door");
  {
    WifiConfig c = GetWifiConfig();
    c.ap.ssid = "my own";
    CHECK(SetWifiConfig(c).ok());
  }
  Pass(5);
  Boot();
  Pass(5);
  CHECK(s_ap && s_ap_ssid == "my own");  // From an older version.
  DeviceNameChanged("window");
  mgos_sys_config.name = "window";
  CHECK(Home());
  Pass(200);
  ResetWifiConfig();
  Pass(5);
  CHECK(s_ap && s_ap_ssid == "window");
  Factory();
  mgos_sys_config.name = "a-name-that-is-longer-than-a-network-can-be";
  Boot();
  Pass(5);
  CHECK(s_ap && s_ap_ssid == "a-name-that-is-longer-than-a-ne");
  printf("Device that got its name from an older version\n");
  Factory();
  mgos_sys_config.name = "garage";
  Boot();
  Pass(5);
  CHECK(s_ap && s_ap_ssid == "garage");
  mgos_sys_config.name = nullptr;

  printf("Password that older versions accepted does not prevent other changes\n");
  Factory();
  mgos_sys_config.wifi.ap.pass = "short";
  mgos_sys_config.wifi.sta = {true, "home", "12345678", "", "", "", "", ""};
  Boot();
  Pass(60);
  CHECK(Home("home"));

  printf("Hotspot enabled permanently\n");
  Factory();
  Pass(10);
  {
    WifiConfig c = GetWifiConfig();
    c.ap.enable = true;
    CHECK(SetWifiConfig(c).ok());
  }
  Pass(100000);
  CHECK(s_ap);
  Boot();
  Pass(100000);
  CHECK(s_ap);
  CHECK(Home());
  Pass(100000);
  CHECK(s_ap && s_connected);

  printf("Each network has its own time server\n");
  Factory();
  Pass(10);
  {
    WifiConfig c = GetWifiConfig();
    c.sta.enable = c.sta1.enable = true;
    c.sta.ssid = "home";
    c.sta1.ssid = "garden";
    c.sta.ntp_server = "192.168.1.1";
    CHECK(SetWifiConfig(c).ok());
  }
  Pass(10);
  CHECK(s_connected && s_ntp == "192.168.1.1");
  CHECK(GetWifiInfo().sta_ntp == "192.168.1.1");
  CHECK(GetWifiInfo().sta_auth_mode == 3 && GetWifiInfo().sta_channel == 6);
  Boot();
  Pass(10);
  CHECK(s_connected && s_ntp == "192.168.1.1");
  s_reachable = "garden";
  Boot();
  Pass(10);
  CHECK(s_connected && s_ssid == "garden" && s_ntp.empty());
  CHECK(GetWifiInfo().sta_ntp == "pool.ntp.org");
  {
    WifiConfig c = GetWifiConfig();
    c.sta1.ntp_server = "ntp.example.com";
    CHECK(SetWifiConfig(c).ok());
  }
  Pass(10);
  CHECK(s_connected && s_ntp == "ntp.example.com");
  s_reachable = "home";

  printf("Roaming\n");
  Factory();
  Pass(10);
  CHECK(Home());
  Pass(200);
  {
    WifiConfig c = GetWifiConfig();
    CHECK(c.sta_roam_rssi_thr == -80 && c.sta_11k == 0 && c.sta_11v == 0 && c.sta_11r == 0);
    c.sta_roam_rssi_thr = -40;
    CHECK(!SetWifiConfig(c).ok());
    c.sta_roam_rssi_thr = -70;
    CHECK(SetWifiConfig(c).ok());
    CHECK(s_connected && mgos_sys_config.wifi.sta_roam_rssi_thr == -70);  // At once.
    Pass(5);
    CHECK(s_connected && GetWifiConfig().sta_roam_rssi_thr == -70);
    c.sta_11v = 1;
    CHECK(SetWifiConfig(c).ok());
    Pass(10);
    CHECK(s_connected && mgos_sys_config.wifi.sta_11v && !mgos_sys_config.wifi.sta_11k);
    CHECK(mgos_sys_config.wifi.sta_roam_rssi_thr == -70);
    c.sta.ssid = "other";
    c.sta_11r = 1;
    CHECK(SetWifiConfig(c).ok());
    Pass(60);
    CHECK(s_connected && !mgos_sys_config.wifi.sta_11r && mgos_sys_config.wifi.sta_11v);  // Reverted.
  }
  Boot();
  Pass(10);
  CHECK(GetWifiConfig().sta_roam_rssi_thr == -70 && GetWifiConfig().sta_11v == 1 && GetWifiConfig().sta_11r == 0);

  printf("Time server of an older version is used for both networks\n");
  Factory();
  mgos_sys_config.wifi.sta = {true, "home", "12345678", "", "", "", "", ""};
  mgos_sys_config.sntp_server = "ntp.example.com";
  mgos_sys_config.sntp_dhcp = false;
  Boot();
  Pass(10);
  CHECK(s_connected && s_ntp == "ntp.example.com");
  CHECK(GetWifiConfig().sta.ntp_server == "ntp.example.com");
  CHECK(GetWifiConfig().sta1.ntp_server == "ntp.example.com");
  CHECK(!strcmp(mgos_sys_config.sntp_server, "pool.ntp.org") && mgos_sys_config.sntp_dhcp);
  {
    WifiConfig c = GetWifiConfig();
    c.sta.ntp_server = "";
    CHECK(SetWifiConfig(c).ok());
  }
  Pass(10);
  Boot();
  Pass(10);
  CHECK(s_connected && s_ntp.empty() && GetWifiConfig().sta.ntp_server.empty());

  printf(s_failed ? "%d FAILED\n" : "All tests passed\n", s_failed);
  return s_failed != 0;
}
