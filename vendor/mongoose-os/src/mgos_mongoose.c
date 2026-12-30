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

#include "mgos_mongoose_internal.h"

#include <stdio.h>
#include <stdlib.h>

#include "common/cs_dbg.h"
#include "common/queue.h"

#include "mgos_hal.h"
#include "mgos_mongoose_net.h"
#include "mgos_sys_config.h"
#include "mgos_timers_internal.h"
#include "mgos_utils.h"
#ifdef MGOS_HAVE_WIFI
#include "mgos_wifi.h"
#endif

#ifndef IRAM
#define IRAM
#endif

struct mg_mgr s_mgr;
static bool s_feed_wdt;
static size_t s_min_free_heap_size;

struct cb_info {
  mgos_poll_cb_t cb;
  void *cb_arg;
  SLIST_ENTRY(cb_info) poll_cbs;
};
SLIST_HEAD(s_poll_cbs, cb_info) s_poll_cbs = SLIST_HEAD_INITIALIZER(s_poll_cbs);

IRAM struct mg_mgr *mgos_get_mgr() {
  return &s_mgr;
}

int mongoose_poll(int ms) {
  int ret = 0;
  {
    struct cb_info *ci, *cit;
    SLIST_FOREACH_SAFE(ci, &s_poll_cbs, poll_cbs, cit) {
      ci->cb(ci->cb_arg);
    }
  }

  if (s_feed_wdt) mgos_wdt_feed();

  if (mgos_timers_poll()) ret = 1;

  mg_mgr_poll(&s_mgr, ms);
  if (mgos_mongoose_net_was_active()) ret = 1;

  if (s_min_free_heap_size > 0 &&
      mgos_get_min_free_heap_size() < s_min_free_heap_size) {
    s_min_free_heap_size = mgos_get_min_free_heap_size();
    LOG(LL_INFO, ("New heap free LWM: %d", (int) s_min_free_heap_size));
  }

  return ret;
}

int mongoose_next_poll_ms(int max_ms) {
  const int next_timer_ms = mgos_timers_get_next_ms();
  return (next_timer_ms >= 0 && next_timer_ms < max_ms ? next_timer_ms
                                                       : max_ms);
}

void mgos_add_poll_cb(mgos_poll_cb_t cb, void *cb_arg) {
  struct cb_info *ci = (struct cb_info *) calloc(1, sizeof(*ci));
  ci->cb = cb;
  ci->cb_arg = cb_arg;
  SLIST_INSERT_HEAD(&s_poll_cbs, ci, poll_cbs);
}

void mgos_remove_poll_cb(mgos_poll_cb_t cb, void *cb_arg) {
  struct cb_info *ci, *cit;
  SLIST_FOREACH_SAFE(ci, &s_poll_cbs, poll_cbs, cit) {
    if (ci->cb == cb && ci->cb_arg == cb_arg) {
      SLIST_REMOVE(&s_poll_cbs, ci, cb_info, poll_cbs);
      free(ci);
    }
  }
}

void mgos_wdt_set_feed_on_poll(bool enable) {
  s_feed_wdt = (enable != false);
}

void mgos_set_enable_min_heap_free_reporting(bool enable) {
  if (!enable && s_min_free_heap_size == 0) return;
  if (enable && s_min_free_heap_size > 0) return;
  s_min_free_heap_size = (enable ? mgos_get_min_free_heap_size() : 0);
}

void mgos_disconnect(struct mg_connection *c) {
  if (c == NULL) return;
  c->is_draining = 1;
}

char *mgos_mongoose_addr_to_str(const struct mg_addr *a, bool port, char *buf,
                                size_t size) {
  const uint8_t *ip = a->addr.ip;
  int n = snprintf(buf, size, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
  if (port && n > 0 && (size_t) n < size) {
    snprintf(buf + n, size - n, ":%u", (unsigned) mg_ntohs(a->port));
  }
  return buf;
}

bool mgos_mongoose_init(void) {
  mgos_mongoose_net_init();
  mg_mgr_init(&s_mgr);
  return mgos_timers_init() == MGOS_INIT_OK;
}
