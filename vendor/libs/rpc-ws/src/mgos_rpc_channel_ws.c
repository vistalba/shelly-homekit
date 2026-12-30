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

#include "mg_rpc_channel_ws.h"

#include "mg_rpc.h"
#include "mg_rpc_channel.h"
#include "mg_rpc_channel_tcp_common.h"

#include "common/cs_dbg.h"

#include "mgos_timers.h"

#define MG_RPC_WS_ORIGIN "https://mongoose-os.com"
#define MG_RPC_WS_PROTOCOL "json-rpc"
#define MG_RPC_WS_URI "/api"

/* Inbound WebSocket channel. */

struct mg_rpc_channel_ws_data {
  struct mg_connection *nc;
  struct mg_str username;
  unsigned int is_open : 1;
  unsigned int sending : 1;
  unsigned int free_data : 1;
};

static void mg_rpc_ws_handler(struct mg_connection *nc, int ev, void *ev_data) {
  struct mg_rpc_channel *ch = (struct mg_rpc_channel *) nc->fn_data;
  if (ch == NULL) {
    nc->is_closing = 1;
    return;
  }
  struct mg_rpc_channel_ws_data *chd =
      (struct mg_rpc_channel_ws_data *) ch->channel_data;
  if (chd == NULL) return;
  switch (ev) {
    case MG_EV_WS_OPEN: {
      LOG(LL_INFO, ("%p WS handshake done", ch));
      chd->is_open = true;
      ch->ev_handler(ch, MG_RPC_CHANNEL_OPEN, NULL);
      break;
    }
    case MG_EV_WS_MSG: {
      const struct mg_ws_message *wm = (const struct mg_ws_message *) ev_data;
      struct mg_str f = mgos_str(wm->data);
      ch->ev_handler(ch, MG_RPC_CHANNEL_FRAME_RECD, &f);
      break;
    }
    case MG_EV_WRITE: {
      if (!chd->sending || nc->send.len > 0) break;
      chd->sending = false;
      ch->ev_handler(ch, MG_RPC_CHANNEL_FRAME_SENT, (void *) 1);
      break;
    }
    case MG_EV_ERROR: {
      LOG(LL_ERROR, ("%p WS error: %s", ch, (const char *) ev_data));
      break;
    }
    case MG_EV_CLOSE: {
      const bool was_open = chd->is_open, was_sending = chd->sending;
      nc->fn_data = NULL;
      chd->nc = NULL;
      chd->is_open = chd->sending = false;
      if (was_open) {
        LOG(LL_DEBUG, ("%p CLOSED", ch));
        if (was_sending) {
          ch->ev_handler(ch, MG_RPC_CHANNEL_FRAME_SENT, (void *) 0);
        }
        ch->ev_handler(ch, MG_RPC_CHANNEL_CLOSED, NULL);
      }
      break;
    }
  }
}

static void mg_rpc_channel_ws_in_ch_connect(struct mg_rpc_channel *ch) {
  (void) ch;
}

static bool mg_rpc_channel_ws_send_frame(struct mg_rpc_channel *ch,
                                         const struct mg_str f) {
  struct mg_rpc_channel_ws_data *chd =
      (struct mg_rpc_channel_ws_data *) ch->channel_data;
  if (chd->nc == NULL || chd->sending) return false;
  chd->sending = true;
  mg_ws_send(chd->nc, f.p, f.len, WEBSOCKET_OP_TEXT);
  return true;
}

static void mg_rpc_channel_ws_ch_close(struct mg_rpc_channel *ch) {
  struct mg_rpc_channel_ws_data *chd =
      (struct mg_rpc_channel_ws_data *) ch->channel_data;
  if (chd->nc != NULL) {
    chd->nc->is_closing = 1;
  } else {
    ch->ev_handler(ch, MG_RPC_CHANNEL_CLOSED, NULL);
  }
}

static void mg_rpc_channel_ws_ch_destroy(struct mg_rpc_channel *ch) {
  struct mg_rpc_channel_ws_data *chd =
      (struct mg_rpc_channel_ws_data *) ch->channel_data;
  mg_strfree(&chd->username);
  if (chd->free_data) {
    free(chd);
    ch->channel_data = NULL;
  }
  free(ch);
}

static const char *mg_rpc_channel_ws_in_get_type(struct mg_rpc_channel *ch) {
  (void) ch;
  return "WS_in";
}

static bool mg_rpc_channel_ws_in_get_authn_info(
    struct mg_rpc_channel *ch, const char *auth_domain, const char *auth_file,
    struct mg_rpc_authn_info *authn) {
  struct mg_rpc_channel_ws_data *chd =
      (struct mg_rpc_channel_ws_data *) ch->channel_data;
  if (chd->username.len == 0) return false;
  authn->username = mg_strdup(chd->username);
  (void) auth_domain;
  (void) auth_file;
  return true;
}

static char *mg_rpc_channel_ws_get_info(struct mg_rpc_channel *ch) {
  struct mg_rpc_channel_ws_data *chd =
      (struct mg_rpc_channel_ws_data *) ch->channel_data;
  return (chd->nc != NULL ? mg_rpc_channel_tcp_get_info(chd->nc) : NULL);
}

struct mg_rpc_channel *mg_rpc_channel_ws_in(struct mg_connection *nc,
                                            struct mg_str username) {
  struct mg_rpc_channel *ch = (struct mg_rpc_channel *) calloc(1, sizeof(*ch));
  ch->ch_connect = mg_rpc_channel_ws_in_ch_connect;
  ch->send_frame = mg_rpc_channel_ws_send_frame;
  ch->ch_close = mg_rpc_channel_ws_ch_close;
  ch->ch_destroy = mg_rpc_channel_ws_ch_destroy;
  ch->get_type = mg_rpc_channel_ws_in_get_type;
  ch->is_persistent = mg_rpc_channel_false;
  ch->is_broadcast_enabled = mg_rpc_channel_true;
  ch->get_authn_info = mg_rpc_channel_ws_in_get_authn_info;
  ch->get_info = mg_rpc_channel_ws_get_info;
  struct mg_rpc_channel_ws_data *chd =
      (struct mg_rpc_channel_ws_data *) calloc(1, sizeof(*chd));
  chd->username = mg_strdup(username);
  chd->free_data = true;
  chd->is_open = true;
  ch->channel_data = chd;
  nc->fn_data = ch;
  nc->fn = mg_rpc_ws_handler;
  chd->nc = nc;
  return ch;
}

/* Outbound WebSocket channel. */

struct mg_rpc_channel_ws_out_data {
  struct mg_rpc_channel_ws_data wsd; /* Note: Has to be first */
  struct mg_rpc_channel_ws_out_cfg *cfg;
  struct mg_mgr *mgr;
  int reconnect_interval;
  mgos_timer_id idle_timer_id;
  mgos_timer_id reconnect_timer_id;
};

static void mg_rpc_channel_ws_out_ch_close(struct mg_rpc_channel *ch);
static void mg_rpc_channel_ws_out_reconnect(struct mg_rpc_channel *ch);

static void idle_timer_cb(void *arg) {
  struct mg_rpc_channel *ch = (struct mg_rpc_channel *) arg;
  struct mg_rpc_channel_ws_out_data *chd =
      (struct mg_rpc_channel_ws_out_data *) ch->channel_data;
  chd->idle_timer_id = MGOS_INVALID_TIMER_ID;
  if (chd->wsd.nc == NULL || ch->is_persistent(ch)) return;
  LOG(LL_INFO, ("%p CLOSING (idle)", ch));
  mg_rpc_channel_ws_out_ch_close(ch);
}

static void clear_idle_timer(struct mg_rpc_channel_ws_out_data *chd) {
  mgos_clear_timer(chd->idle_timer_id);
  chd->idle_timer_id = MGOS_INVALID_TIMER_ID;
}

static void reset_idle_timer(struct mg_rpc_channel *ch) {
  struct mg_rpc_channel_ws_out_data *chd =
      (struct mg_rpc_channel_ws_out_data *) ch->channel_data;
  clear_idle_timer(chd);
  if (chd->cfg->idle_close_timeout > 0 && chd->wsd.nc != NULL) {
    chd->idle_timer_id = mgos_set_timer(chd->cfg->idle_close_timeout * 1000, 0,
                                        idle_timer_cb, ch);
  }
}

static void mg_rpc_ws_out_handler(struct mg_connection *nc, int ev,
                                  void *ev_data) {
  struct mg_rpc_channel *ch = (struct mg_rpc_channel *) nc->fn_data;
  if (ch == NULL) return;
  struct mg_rpc_channel_ws_out_data *chd =
      (struct mg_rpc_channel_ws_out_data *) ch->channel_data;
  switch (ev) {
    case MG_EV_CONNECT: {
      LOG(LL_DEBUG, ("%p TCP connected", ch));
      chd->wsd.sending = false;
      break;
    }
    case MG_EV_WS_OPEN: {
      mg_rpc_ws_handler(nc, ev, ev_data);
      chd->reconnect_interval = chd->cfg->reconnect_interval_min;
      reset_idle_timer(ch);
      break;
    }
    case MG_EV_WS_MSG:
    case MG_EV_WRITE: {
      mg_rpc_ws_handler(nc, ev, ev_data);
      reset_idle_timer(ch);
      break;
    }
    case MG_EV_ERROR: {
      mg_rpc_ws_handler(nc, ev, ev_data);
      break;
    }
    case MG_EV_CLOSE: {
      /* If the channel is being closed, we need to be careful because channel
       * data has already been destroyed. */
      const bool is_persistent = ch->is_persistent(ch);
      clear_idle_timer(chd);
      mg_rpc_ws_handler(nc, ev, ev_data);
      if (is_persistent) mg_rpc_channel_ws_out_reconnect(ch);
      break;
    }
  }
}

static void mg_rpc_channel_ws_out_ch_connect(struct mg_rpc_channel *ch) {
  struct mg_rpc_channel_ws_out_data *chd =
      (struct mg_rpc_channel_ws_out_data *) ch->channel_data;
  if (chd->wsd.nc != NULL) return;
  const struct mg_rpc_channel_ws_out_cfg *cfg = chd->cfg;
  LOG(LL_INFO, ("%p Connecting to %s", ch, cfg->server_address.p));
  chd->wsd.nc =
      mg_ws_connect(chd->mgr, cfg->server_address.p, mg_rpc_ws_out_handler, ch,
                    "Origin: %s\r\nSec-WebSocket-Protocol: %s\r\n%.*s",
                    MG_RPC_WS_ORIGIN, MG_RPC_WS_PROTOCOL,
                    (int) cfg->handshake_headers.len,
                    (cfg->handshake_headers.len > 0 ? cfg->handshake_headers.p
                                                    : ""));
  if (chd->wsd.nc == NULL) {
    mg_rpc_channel_ws_out_reconnect(ch);
  }
}

static const char *mg_rpc_channel_ws_out_get_type(struct mg_rpc_channel *ch) {
  (void) ch;
  return "WS_out";
}

static bool mg_rpc_channel_ws_out_get_authn_info(
    struct mg_rpc_channel *ch, const char *auth_domain, const char *auth_file,
    struct mg_rpc_authn_info *authn) {
  (void) ch;
  (void) auth_domain;
  (void) auth_file;
  (void) authn;

  return false;
}

static bool mg_rpc_channel_ws_out_is_persistent(struct mg_rpc_channel *ch) {
  struct mg_rpc_channel_ws_out_data *chd =
      (struct mg_rpc_channel_ws_out_data *) ch->channel_data;
  return (chd->cfg->reconnect_interval_max > 0);
}

static void mg_rpc_channel_ws_out_ch_close(struct mg_rpc_channel *ch) {
  struct mg_rpc_channel_ws_out_data *chd =
      (struct mg_rpc_channel_ws_out_data *) ch->channel_data;
  chd->cfg->reconnect_interval_min = chd->cfg->reconnect_interval_max = 0;
  mg_rpc_channel_ws_ch_close(ch);
}

static void mg_rpc_channel_ws_out_destroy_cfg(
    struct mg_rpc_channel_ws_out_cfg *cfg);

static void mg_rpc_channel_ws_out_ch_destroy(struct mg_rpc_channel *ch) {
  struct mg_rpc_channel_ws_out_data *chd =
      (struct mg_rpc_channel_ws_out_data *) ch->channel_data;
  mg_rpc_channel_ws_out_destroy_cfg(chd->cfg);
  clear_idle_timer(chd);
  mgos_clear_timer(chd->reconnect_timer_id);
  mg_rpc_channel_ws_ch_destroy(ch);
}

static void reconnect_timer_cb(void *arg) {
  struct mg_rpc_channel *ch = (struct mg_rpc_channel *) arg;
  struct mg_rpc_channel_ws_out_data *chd =
      (struct mg_rpc_channel_ws_out_data *) ch->channel_data;
  chd->reconnect_timer_id = MGOS_INVALID_TIMER_ID;
  mg_rpc_channel_ws_out_ch_connect(ch);
}

static void mg_rpc_channel_ws_out_reconnect(struct mg_rpc_channel *ch) {
  struct mg_rpc_channel_ws_out_data *chd =
      (struct mg_rpc_channel_ws_out_data *) ch->channel_data;
  if (chd->reconnect_interval > chd->cfg->reconnect_interval_max) {
    chd->reconnect_interval = chd->cfg->reconnect_interval_max;
  }
  if (chd->reconnect_interval == 0) return;
  LOG(LL_DEBUG, ("reconnect in %d", chd->reconnect_interval));

  mgos_clear_timer(chd->reconnect_timer_id);
  chd->reconnect_timer_id = mgos_set_timer(chd->reconnect_interval * 1000, 0,
                                           reconnect_timer_cb, ch);
  chd->reconnect_interval *= 2;
}

static struct mg_rpc_channel_ws_out_cfg *mg_rpc_channel_ws_out_copy_cfg(
    const struct mg_rpc_channel_ws_out_cfg *in) {
  struct mg_rpc_channel_ws_out_cfg *out =
      (struct mg_rpc_channel_ws_out_cfg *) calloc(1, sizeof(*out));
  if (out == NULL) return NULL;
  /* These will be passed to mongoose and need to be NUL-terminated. */
  out->server_address = mg_strdup_nul(in->server_address);
  out->handshake_headers = mg_strdup_nul(in->handshake_headers);
  out->reconnect_interval_min = in->reconnect_interval_min;
  out->reconnect_interval_max = in->reconnect_interval_max;
  out->idle_close_timeout = in->idle_close_timeout;
  return out;
}

static void mg_rpc_channel_ws_out_destroy_cfg(
    struct mg_rpc_channel_ws_out_cfg *cfg) {
  mg_strfree(&cfg->server_address);
  mg_strfree(&cfg->handshake_headers);
  memset(cfg, 0, sizeof(*cfg));
  free(cfg);
}

struct mg_rpc_channel *mg_rpc_channel_ws_out(
    struct mg_mgr *mgr, const struct mg_rpc_channel_ws_out_cfg *cfg) {
  struct mg_rpc_channel *ch = (struct mg_rpc_channel *) calloc(1, sizeof(*ch));
  ch->ch_connect = mg_rpc_channel_ws_out_ch_connect;
  ch->send_frame = mg_rpc_channel_ws_send_frame;
  ch->ch_close = mg_rpc_channel_ws_out_ch_close;
  ch->ch_destroy = mg_rpc_channel_ws_out_ch_destroy;
  ch->get_type = mg_rpc_channel_ws_out_get_type;
  ch->is_persistent = mg_rpc_channel_ws_out_is_persistent;
  ch->is_broadcast_enabled = mg_rpc_channel_true;
  ch->get_authn_info = mg_rpc_channel_ws_out_get_authn_info;
  ch->get_info = mg_rpc_channel_ws_get_info;
  struct mg_rpc_channel_ws_out_data *chd =
      (struct mg_rpc_channel_ws_out_data *) calloc(1, sizeof(*chd));
  chd->wsd.free_data = false;
  chd->cfg = mg_rpc_channel_ws_out_copy_cfg(cfg);
  chd->mgr = mgr;
  chd->reconnect_interval = cfg->reconnect_interval_min;
  ch->channel_data = chd;
  return ch;
}
