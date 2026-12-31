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

#include "mgos_sntp.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common/cs_dbg.h"

#include "mgos_event.h"
#include "mgos_mongoose.h"
#include "mgos_net.h"
#include "mgos_sys_config.h"
#include "mgos_time.h"
#include "mgos_timers.h"
#include "mgos_utils.h"

struct mgos_sntp_state {
  struct mg_connection *nc;
  double last_synced_uptime;
  mgos_timer_id retry_timer_id;
  unsigned int retry_timeout_ms : 24;
  unsigned int sync_ok : 1;
  unsigned int idx : 1;
  char local_server[16];
  char *set_server;
};

static struct mgos_sntp_state s_state;
static void mgos_sntp_retry(void);

static void mgos_sntp_ev(struct mg_connection *nc, int ev, void *ev_data) {
  switch (ev) {
    case MG_EV_SNTP_TIME: {
      char addr[32];
      const double t = *((const uint64_t *) ev_data) / 1000.0;
      const double now = mg_time();
      LOG(LL_INFO,
          ("SNTP reply from %s: time %lf, local %lf, delta %lf",
           mgos_mongoose_addr_to_str(&nc->rem, false, addr, sizeof(addr)), t,
           now, t - now));
      if (mgos_settimeofday(t, NULL) != 0) {
        LOG(LL_ERROR, ("Failed to set time"));
      }
      s_state.sync_ok = true;
      s_state.retry_timeout_ms = 0;
      s_state.last_synced_uptime = mgos_uptime();
      if (s_state.retry_timer_id != MGOS_INVALID_TIMER_ID) {
        mgos_clear_timer(s_state.retry_timer_id);
        s_state.retry_timer_id = MGOS_INVALID_TIMER_ID;
      }
      break;
    }
    case MG_EV_ERROR:
      LOG(LL_ERROR, ("SNTP error: %s", (const char *) ev_data));
      break;
    case MG_EV_CLOSE:
      if (s_state.nc == nc) {
        s_state.nc = NULL;
        mgos_sntp_retry();
      }
      break;
  }
}

static bool mgos_sntp_query(const char *server) {
  char url[128];
  if (s_state.nc != NULL) {
    s_state.nc->is_closing = 1;
    s_state.nc = NULL;
  }
  if (server == NULL) {
    return false;
  }
  s_state.sync_ok = false;
  const char *p = strstr(server, "://");
  if (p != NULL) server = p + 3;
  snprintf(url, sizeof(url), "udp://%s%s", server,
           (strchr(server, ':') == NULL ? ":123" : ""));
  LOG(LL_DEBUG, ("SNTP query to %s", url));
  s_state.nc = mg_sntp_connect(mgos_get_mgr(), url, mgos_sntp_ev, NULL);
  return (s_state.nc != NULL);
}

const char *mgos_sntp_get_server(void) {
  if (s_state.set_server != NULL) return s_state.set_server;
  if (s_state.local_server[0] != '\0' &&
      mgos_sys_config_get_sntp_use_dhcp_ntp_server()) {
    return s_state.local_server;
  }
  return mgos_sys_config_get_sntp_server();
}

void mgos_sntp_set_server(const char *server) {
  if (server == NULL) server = "";
  if (strcmp(server, s_state.set_server ? s_state.set_server : "") == 0) return;
  free(s_state.set_server);
  s_state.set_server = (server[0] != '\0' ? strdup(server) : NULL);
  mgos_sntp_sync();
}

static void mgos_sntp_retry_timer_cb(void *user_data) {
  s_state.retry_timer_id = MGOS_INVALID_TIMER_ID;
  mgos_sntp_query(s_state.idx == 0 || s_state.set_server != NULL
                      ? mgos_sntp_get_server()
                      : mgos_sys_config_get_sntp_server());
  /*
   * Response may never arrive, so we schedule a retry immediately.
   * Successful response will clear the timer.
   */
  mgos_sntp_retry();
  (void) user_data;
}

static void mgos_sntp_retry(void) {
  if (!mgos_sys_config_get_sntp_enable()) return;
  if (s_state.retry_timer_id != MGOS_INVALID_TIMER_ID) return;
  int rt_ms = 0;
  if (s_state.sync_ok) {
    rt_ms = mgos_sys_config_get_sntp_update_interval() * 1000;
    if (rt_ms == 0) return;
  } else {
    rt_ms = s_state.retry_timeout_ms * 2;
    if (rt_ms < mgos_sys_config_get_sntp_retry_min() * 1000) {
      rt_ms = mgos_sys_config_get_sntp_retry_min() * 1000;
    }
    if (rt_ms > mgos_sys_config_get_sntp_retry_max() * 1000) {
      rt_ms = mgos_sys_config_get_sntp_retry_max() * 1000;
    }
    s_state.retry_timeout_ms = rt_ms;
  }
  if (s_state.idx == 1 || s_state.sync_ok) {
    s_state.idx = 0;
  } else {
    s_state.idx = 1;
  }
  rt_ms = (int) mgos_rand_range(rt_ms * 0.9, rt_ms * 1.1);
  LOG(LL_DEBUG, ("SNTP next query in %d ms", rt_ms));
  s_state.retry_timer_id =
      mgos_set_timer(rt_ms, 0, mgos_sntp_retry_timer_cb, NULL);
}

static void mgos_sntp_update_server(void) {
  struct mgos_net_ip_info ip_info;
  memset(&ip_info, 0, sizeof(ip_info));
  if (mgos_net_get_ip_info(MGOS_NET_IF_TYPE_ETHERNET, 0, &ip_info) &&
      ip_info.ip.sin_addr.s_addr != 0 && ip_info.ntp.sin_addr.s_addr != 0) {
    goto out;
  }
  memset(&ip_info, 0, sizeof(ip_info));
  if (mgos_net_get_ip_info(MGOS_NET_IF_TYPE_WIFI, 0, &ip_info) &&
      ip_info.ip.sin_addr.s_addr != 0 && ip_info.ntp.sin_addr.s_addr != 0) {
    goto out;
  }
  memset(&ip_info, 0, sizeof(ip_info));
  if (mgos_net_get_ip_info(MGOS_NET_IF_TYPE_PPP, 0, &ip_info) &&
      ip_info.ip.sin_addr.s_addr != 0 && ip_info.ntp.sin_addr.s_addr != 0) {
    goto out;
  }

out:
  if (ip_info.ntp.sin_addr.s_addr != 0 &&
      mgos_sys_config_get_sntp_use_dhcp_ntp_server()) {
    mgos_net_ip_to_str(&ip_info.ntp, s_state.local_server);
    LOG(LL_DEBUG, ("Setting %s server to %s", "NTP", s_state.local_server));
  } else {
    s_state.local_server[0] = '\0';
  }
}

static void mgos_sntp_net_ev(int ev, void *evd, void *arg) {
  if (ev != MGOS_NET_EV_IP_ACQUIRED) return;
  mgos_sntp_update_server();
  mgos_sntp_retry();
  s_state.idx = 0;  // Start with local server.
  (void) evd;
  (void) arg;
}

void mgos_sntp_sync(void) {
  if (!mgos_sys_config_get_sntp_enable()) return;
  mgos_clear_timer(s_state.retry_timer_id);
  s_state.retry_timer_id = MGOS_INVALID_TIMER_ID;
  mgos_sntp_update_server();
  s_state.sync_ok = false;
  s_state.retry_timeout_ms = 0;
  s_state.idx = 1; /* Will be 0 at the next query: start with local server. */
  mgos_sntp_retry();
}

double mgos_sntp_get_last_synced_uptime(void) {
  return s_state.last_synced_uptime;
}

bool mgos_sntp_init(void) {
  if (!mgos_sys_config_get_sntp_enable()) return true;
  mgos_event_add_group_handler(MGOS_EVENT_GRP_NET, mgos_sntp_net_ev, NULL);
  return true;
}
