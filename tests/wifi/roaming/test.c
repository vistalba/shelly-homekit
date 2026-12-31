// Which access point does the device use? With several of them that restart, simulated clock and radio.
// Usage: tests/wifi/run.sh [-v]
#include "mgos_wifi_hal.h"
#include "mgos_wifi_sta.h"

void mgos_wifi_sta_ev_handler(int ev, void *evd, void *cb_arg);

struct ap {
  const char *ssid;
  int rssi;  // 0: is off.
  bool no_dhcp;
} aps[5];
bool verbose;
double now_s;
int cfg_threshold;
bool cfg_11v;
struct mgos_config mgos_sys_config;
static int cur, target, connects, scans, failed;  // Index of AP + 1.
static struct timer {
  int64_t at, every;
  void (*cb)(void *);
  void *arg;
} timers[50];
static int64_t now;

int64_t mgos_uptime_micros(void) {
  return now;
}
mgos_timer_id mgos_set_timer(int ms, int flags, void (*cb)(void *), void *arg) {
  for (size_t i = 1; i < ARRAY_SIZE(timers); i++) {
    if (timers[i].cb != NULL) continue;
    timers[i] = (struct timer){now + ms * 1000LL, flags ? ms * 1000LL : 0, cb, arg};
    return i;
  }
  abort();
}
void mgos_clear_timer(mgos_timer_id id) {
  timers[id].cb = NULL;
}
void mgos_invoke_cb(void (*cb)(void *), void *arg, bool from_isr) {
  mgos_set_timer(0, 0, cb, arg);
  (void) from_isr;
}
static void pass(double seconds) {
  int64_t end = now + seconds * 1000000;
  while (true) {
    struct timer *t = NULL;
    for (size_t i = 1; i < ARRAY_SIZE(timers); i++) {
      if (timers[i].cb && timers[i].at <= end && (t == NULL || timers[i].at < t->at)) t = &timers[i];
    }
    if (t == NULL) break;
    if (t->at > now) now = t->at;
    now_s = now / 1e6;
    struct timer t2 = *t;
    if (t->every > 0) {
      t->at += t->every;
    } else {
      t->cb = NULL;
    }
    t2.cb(t2.arg);
  }
  now = end;
  now_s = now / 1e6;
}

void wifi_lock(void) {
}
void wifi_unlock(void) {
}
void mgos_conf_set_str(const char **to, const char *s) {
  free((char *) *to);
  *to = (s != NULL ? strdup(s) : NULL);
}
bool mgos_config_wifi_sta_copy(const struct mgos_config_wifi_sta *from, struct mgos_config_wifi_sta *to) {
  *to = *from;
  to->last_bssid = (from->last_bssid ? strdup(from->last_bssid) : NULL);
  return true;
}
void mgos_config_wifi_sta_free(struct mgos_config_wifi_sta *c) {
  free((char *) c->last_bssid);
}
bool mgos_wifi_validate_sta_cfg(const struct mgos_config_wifi_sta *cfg, char **msg) {
  (void) cfg;
  (void) msg;
  return true;
}
int mgos_wifi_sta_get_rssi(void) {
  return cur ? aps[cur - 1].rssi : 0;
}
static void scan_done(void *arg) {
  struct mgos_wifi_scan_result res[ARRAY_SIZE(aps)] = {0};
  int n = 0;
  for (size_t i = 0; i < ARRAY_SIZE(aps); i++) {
    if (aps[i].rssi == 0) continue;
    strcpy(res[n].ssid, aps[i].ssid);
    res[n].bssid[0] = 2;
    res[n].bssid[5] = i + 1;
    res[n].auth_mode = MGOS_WIFI_AUTH_MODE_WPA2_PSK;
    res[n].channel = i + 1;
    res[n++].rssi = aps[i].rssi;
  }
  ((mgos_wifi_scan_cb_t) arg)(n, res, NULL);
}
void mgos_wifi_scan(mgos_wifi_scan_cb_t cb, void *arg) {
  scans++;
  mgos_set_timer(2000, 0, scan_done, cb);
  (void) arg;
}
static void got_ip(void *arg) {
  if (cur != 0 && !aps[cur - 1].no_dhcp) mgos_wifi_sta_ev_handler(MGOS_WIFI_EV_STA_IP_ACQUIRED, NULL, NULL);
  (void) arg;
}
static void connected(void *arg) {
  if (target == 0) return;
  if (aps[target - 1].rssi == 0) {
    struct mgos_wifi_sta_disconnected_arg d = {201};
    mgos_wifi_sta_ev_handler(MGOS_WIFI_EV_STA_DISCONNECTED, &d, NULL);
    return;
  }
  cur = target;
  connects++;
  struct mgos_wifi_sta_connected_arg c = {{2, 0, 0, 0, 0, cur}, cur, aps[cur - 1].rssi};
  mgos_wifi_sta_ev_handler(MGOS_WIFI_EV_STA_CONNECTED, &c, NULL);
  mgos_set_timer(500, 0, got_ip, NULL);
  (void) arg;
}
bool mgos_wifi_dev_sta_setup(const struct mgos_config_wifi_sta *cfg) {
  cur = target = 0;
  if (cfg->bssid != NULL) sscanf(cfg->bssid, "02:00:00:00:00:%x", (unsigned *) &target);
  return true;
}
bool mgos_wifi_dev_sta_connect(void) {
  mgos_set_timer(1000, 0, connected, NULL);
  return true;
}
bool mgos_wifi_dev_sta_disconnect(void) {
  cur = target = 0;
  return true;
}
void mgos_wifi_dev_event_cb(const struct mgos_wifi_dev_event_info *dei) {
  (void) dei;
}

#define CHECK(x)                                                                            \
  do {                                                                                      \
    bool ok = (x);                                                                          \
    printf("  %s %s (%.0f s, AP %d)\n", ok ? "PASS" : "FAIL", #x, now_s, cur); \
    failed += !ok;                                                                          \
  } while (0)
#define ONLINE(n) (cur == (n) && mgos_wifi_get_status() == MGOS_WIFI_IP_ACQUIRED)

static void start(int threshold, struct ap a, struct ap b, struct ap c) {
  mgos_wifi_sta_clear_cfgs();
  pass(5);
  memset(aps, 0, sizeof(aps));
  aps[0] = a;
  aps[1] = b;
  aps[2] = c;
  cfg_threshold = threshold;
  cfg_11v = false;
  struct mgos_config_wifi_sta home = {.enable = true, .ssid = "home", .pass = "12345678"}, second = home;
  second.ssid = "second";
  mgos_wifi_sta_add_cfg(&home);
  mgos_wifi_sta_add_cfg(&second);
  mgos_wifi_connect();
}
static void power(int ap, int rssi) {
  aps[ap - 1].rssi = rssi;
  if (rssi != 0 || cur != ap) return;
  cur = target = 0;
  struct mgos_wifi_sta_disconnected_arg d = {200};
  mgos_wifi_sta_ev_handler(MGOS_WIFI_EV_STA_DISCONNECTED, &d, NULL);
}

int main(int argc, char **argv) {
  verbose = (argc > 1 && strcmp(argv[1], "-v") == 0);
  const struct ap best = {"home", -55}, other = {"home", -72}, none = {"", 0};

  printf("Strongest access point is used\n");
  start(-80, other, best, none);
  pass(20);
  CHECK(ONLINE(2));
  connects = 0;
  pass(3 * 24 * 3600);
  CHECK(ONLINE(2) && connects == 0);

  printf("It restarts for an update\n");
  power(2, 0);
  pass(30);
  CHECK(ONLINE(1));
  pass(120);
  power(2, -55);
  pass(20 * 60);
  CHECK(ONLINE(2));
  connects = 0;
  pass(24 * 3600);
  CHECK(ONLINE(2) && connects == 0);

  printf("All restart one after another\n");
  power(2, 0);
  pass(180);
  power(2, -55);
  power(1, 0);
  pass(180);
  power(1, -72);
  pass(60);
  CHECK(ONLINE(2));

  printf("All are off, best one is the last that returns\n");
  power(1, 0);
  power(2, 0);
  pass(1800);
  CHECK(cur == 0);
  power(1, -72);
  pass(60);
  CHECK(ONLINE(1));
  pass(20 * 60);
  power(2, -55);
  pass(3600);
  CHECK(ONLINE(2));

  printf("Best one is off for a day\n");
  power(2, 0);
  pass(24 * 3600);
  CHECK(ONLINE(1));
  power(2, -55);
  pass(6.1 * 3600);
  CHECK(ONLINE(2));

  printf("Almost the same: no unnecessary changes\n");
  start(-80, (struct ap){"home", -60}, (struct ap){"home", -64}, none);
  pass(20);
  CHECK(ONLINE(1));
  power(1, 0);
  pass(60);
  power(1, -60);
  connects = 0;
  pass(24 * 3600);
  CHECK(ONLINE(2) && connects == 0);

  printf("Threshold\n");
  start(-80, (struct ap){"home", -60}, (struct ap){"home", -67}, none);
  pass(20);
  CHECK(ONLINE(1));
  pass(3600);
  aps[0].rssi = -76;
  pass(900);
  CHECK(ONLINE(1));
  cfg_threshold = -75;
  pass(900);
  CHECK(ONLINE(2));

  printf("Second network, only while the first one is not available\n");
  start(-80, (struct ap){"home", -70}, (struct ap){"second", -40}, none);
  pass(20);
  CHECK(ONLINE(1));
  power(1, 0);
  pass(60);
  CHECK(ONLINE(2));
  pass(3600);
  CHECK(ONLINE(2));
  power(1, -88);
  connects = 0;
  pass(3600);
  CHECK(ONLINE(2) && connects == 0);  // Too weak.
  power(1, -70);
  pass(11 * 60);
  CHECK(ONLINE(1));

  printf("First look for other access points of the same network\n");
  start(-80, (struct ap){"home", -50}, (struct ap){"second", -40}, none);
  pass(20);
  power(1, 0);
  pass(60);
  CHECK(ONLINE(2));
  power(1, -50);
  pass(3600);
  CHECK(ONLINE(1));
  power(3, -70);
  aps[2].ssid = "home";
  power(1, 0);
  pass(60);
  CHECK(ONLINE(3));

  printf("Access point without connection to the router\n");
  start(-80, (struct ap){"home", -50, true}, (struct ap){"home", -70}, none);
  pass(240);
  CHECK(ONLINE(2));

  printf("802.11v: access point asks to change to another one\n");
  start(-80, best, other, none);
  pass(20);
  CHECK(ONLINE(1));
  cfg_11v = true;
  struct mgos_wifi_sta_disconnected_arg d = {12};
  scans = connects = 0;
  target = 2;  // Done by the driver.
  cur = 0;
  mgos_set_timer(300, 0, connected, NULL);
  mgos_wifi_sta_ev_handler(MGOS_WIFI_EV_STA_DISCONNECTED, &d, NULL);
  d.reason = 207;
  mgos_wifi_sta_ev_handler(MGOS_WIFI_EV_STA_DISCONNECTED, &d, NULL);
  pass(5);
  CHECK(ONLINE(2) && scans == 0 && connects == 1);
  char *ssid = mgos_wifi_get_connected_ssid();
  CHECK(strcmp(ssid, "home") == 0);
  free(ssid);
  printf("802.11v: does not work\n");
  target = cur = 0;
  mgos_wifi_sta_ev_handler(MGOS_WIFI_EV_STA_DISCONNECTED, &d, NULL);
  pass(40);
  CHECK(ONLINE(1));

  mgos_wifi_sta_clear_cfgs();
  printf(failed ? "%d FAILED\n" : "All tests passed\n", failed);
  return failed != 0;
}
