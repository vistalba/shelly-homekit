// Stand-ins for the parts of Mongoose OS that mgos_wifi_sta.c uses, implemented by test.c.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CS_P_ESP32 2
#define CS_PLATFORM CS_P_ESP32
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
extern bool verbose;
#define LL_ERROR 0
#define LL_INFO 2
#define LL_DEBUG 3
#define LOG(l, x)                    \
  do {                               \
    if (verbose && (l) <= LL_INFO) { \
      printf("    [%.0f] ", now_s);  \
      printf x;                      \
      puts("");                      \
    }                                \
  } while (0)
extern double now_s;

struct mgos_config_wifi_sta {
  bool enable;
  const char *ssid, *pass, *user, *cert, *bssid, *last_bssid;
  int channel, last_channel;
};
struct mgos_config {
  struct mgos_config_wifi_sta sta, sta1, sta2;
};
extern struct mgos_config mgos_sys_config;
extern int cfg_threshold;
extern bool cfg_11v;
#define mgos_sys_config_get_wifi_sta() ((const struct mgos_config_wifi_sta *) &mgos_sys_config.sta)
#define mgos_sys_config_get_wifi_sta1() ((const struct mgos_config_wifi_sta *) &mgos_sys_config.sta1)
#define mgos_sys_config_get_wifi_sta2() ((const struct mgos_config_wifi_sta *) &mgos_sys_config.sta2)
#define mgos_sys_config_get_wifi_sta_connect_timeout() 15
#define mgos_sys_config_get_wifi_sta_rssi_thr() (-95)
#define mgos_sys_config_get_wifi_sta_roam_rssi_thr() cfg_threshold
#define mgos_sys_config_get_wifi_sta_roam_interval() 600
#define mgos_sys_config_get_wifi_sta_11v() cfg_11v
#define mgos_sys_config_save(c, t, m) (void) 0
bool mgos_config_wifi_sta_copy(const struct mgos_config_wifi_sta *from, struct mgos_config_wifi_sta *to);
void mgos_config_wifi_sta_free(struct mgos_config_wifi_sta *c);
void mgos_conf_set_str(const char **to, const char *s);
#define mgos_conf_str_empty(s) ((s) == NULL || (s)[0] == '\0')

typedef uintptr_t mgos_timer_id;
#define MGOS_INVALID_TIMER_ID 0
#define MGOS_TIMER_REPEAT 1
mgos_timer_id mgos_set_timer(int ms, int flags, void (*cb)(void *), void *arg);
void mgos_clear_timer(mgos_timer_id id);
void mgos_invoke_cb(void (*cb)(void *), void *arg, bool from_isr);
int64_t mgos_uptime_micros(void);
#define MGOS_EVENT_REBOOT_AFTER 1
struct mgos_event_reboot_after_arg {
  int64_t reboot_at_uptime_micros;
};
#define mgos_event_add_handler(ev, cb, arg) (void) (cb)
