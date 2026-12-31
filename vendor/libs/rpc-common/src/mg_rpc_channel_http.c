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

#if defined(MGOS_HAVE_HTTP_SERVER) && MGOS_ENABLE_RPC_CHANNEL_HTTP

#include "mg_rpc_channel_http.h"

#include "mg_rpc.h"
#include "mg_rpc_channel.h"
#include "mg_rpc_channel_tcp_common.h"

#include "common/cs_dbg.h"
#include "common/queue.h"
#include "frozen.h"

#include "mgos_hal.h"
#include "mgos_http_util.h"
#include "mgos_sys_config.h"

#define MAX_HEADERS_SIZE 400
#define MAX_ORIGIN_LEN 128

struct mg_rpc_channel_http_data {
  struct mg_mgr *mgr;
  struct mg_connection *nc;
  unsigned long nc_id;
  struct mg_http_message *hm; /* Only valid while frame is being handled. */
  struct mg_rpc_channel *ch;
  const char *default_auth_domain;
  const char *default_auth_file;
  char *origin; /* Web site that sent the request, if any. */
  unsigned is_keep_alive : 1;
  unsigned is_rest : 1;
  unsigned is_open : 1;
  unsigned closing : 1;
  SLIST_ENTRY(mg_rpc_channel_http_data) next;
};

SLIST_HEAD(s_http_chd, mg_rpc_channel_http_data)
s_http_chd = SLIST_HEAD_INITIALIZER(&s_http_chd);

static void get_headers(const struct mg_rpc_channel_http_data *chd, char *buf,
                        size_t size) {
  int n = snprintf(buf, size, "Content-Type: application/json\r\n");
  if (chd->origin == NULL) return;
  /* HTTP server only lets requests from allowed origins through. */
  snprintf(buf + n, size - n,
           "Access-Control-Allow-Origin: %s\r\n"
           "Access-Control-Allow-Headers: *\r\n"
           "Vary: Origin\r\n",
           chd->origin);
}

static void send_head(const struct mg_rpc_channel_http_data *chd, int code,
                      long content_len) {
  char headers[MAX_HEADERS_SIZE];
  get_headers(chd, headers, sizeof(headers));
  const size_t n = strlen(headers);
  snprintf(headers + n, sizeof(headers) - n, "Connection: %s\r\n",
           (chd->is_keep_alive ? "keep-alive" : "close"));
  mgos_http_send_head(chd->nc, code, headers, content_len);
}

static void ch_closed(void *arg) {
  struct mg_rpc_channel *ch = arg;
  ch->ev_handler(ch, MG_RPC_CHANNEL_CLOSED, NULL);
}

static void close_ch(struct mg_rpc_channel *ch) {
  struct mg_rpc_channel_http_data *chd = ch->channel_data;
  if (chd->closing) return;
  chd->closing = true;
  mgos_invoke_cb(ch_closed, ch, false /* from_isr */);
}

/* Connection could've been closed already but we don't get notified of that,
 * so we do the best we can by checking if the pointer is still valid. */
static bool nc_is_valid(struct mg_rpc_channel *ch) {
  struct mg_connection *c;
  struct mg_rpc_channel_http_data *chd = ch->channel_data;
  if (chd->nc == NULL) return false;
  for (c = chd->mgr->conns; c != NULL; c = c->next) {
    if (c == chd->nc && c->id == chd->nc_id && !c->is_closing) return true;
  }
  chd->nc = NULL;
  close_ch(ch);
  return false;
}

static void mg_rpc_channel_http_ch_connect(struct mg_rpc_channel *ch) {
  (void) ch;
}

static void mg_rpc_channel_http_ch_close(struct mg_rpc_channel *ch) {
  struct mg_rpc_channel_http_data *chd = ch->channel_data;
  if (!nc_is_valid(ch)) {
    return;
  }
  mgos_http_send_error(chd->nc, 400, "Invalid request");
  chd->nc = NULL;
  close_ch(ch);
}

static bool mg_rpc_channel_http_get_authn_info(
    struct mg_rpc_channel *ch, const char *auth_domain, const char *auth_file,
    struct mg_rpc_authn_info *authn) {
  struct mg_rpc_channel_http_data *chd = ch->channel_data;
  struct mg_str username;

  if (auth_domain == NULL || auth_file == NULL) {
    auth_domain = chd->default_auth_domain;
    auth_file = chd->default_auth_file;
  }

  if (auth_domain == NULL || auth_file == NULL || chd->hm == NULL) {
    return false;
  }

  if (!mgos_http_is_authorized(
          chd->nc, chd->hm, auth_domain, auth_file,
          (enum mg_auth_algo) mgos_sys_config_get_rpc_auth_algo(),
          &username)) {
    return false;
  }

  authn->username = mg_strdup(username);
  return true;
}

static void mg_rpc_channel_http_send_not_authorized(struct mg_rpc_channel *ch,
                                                    const char *auth_domain) {
  struct mg_rpc_channel_http_data *chd = ch->channel_data;

  if (auth_domain == NULL) {
    auth_domain = chd->default_auth_domain;
  }

  if (auth_domain == NULL) {
    LOG(LL_ERROR,
        ("no auth_domain configured, can't send non_authorized response"));
    return;
  }

  if (!nc_is_valid(ch)) return;

  char headers[MAX_HEADERS_SIZE];
  get_headers(chd, headers, sizeof(headers));
  /* We send a response, the channel is no more. */
  mgos_http_send_auth_request(
      chd->nc, auth_domain,
      (enum mg_auth_algo) mgos_sys_config_get_rpc_auth_algo(), headers);
  chd->nc = NULL;
  close_ch(ch);
}

static const char *mg_rpc_channel_http_get_type(struct mg_rpc_channel *ch) {
  (void) ch;
  return "HTTP";
}

static char *mg_rpc_channel_http_get_info(struct mg_rpc_channel *ch) {
  struct mg_rpc_channel_http_data *chd = ch->channel_data;
  return (nc_is_valid(ch) ? mg_rpc_channel_tcp_get_info(chd->nc) : NULL);
}

/*
 * Timer callback which emits SENT and CLOSED events to mg_rpc.
 */
static void mg_rpc_channel_http_frame_sent(void *arg) {
  struct mg_rpc_channel *ch = arg;
  struct mg_rpc_channel_http_data *chd = ch->channel_data;
  ch->ev_handler(ch, MG_RPC_CHANNEL_FRAME_SENT, (void *) 1);
  if (!chd->is_keep_alive) {
    close_ch(ch);
  }
}

static void mg_rpc_channel_http_ch_destroy(struct mg_rpc_channel *ch) {
  struct mg_rpc_channel_http_data *chd = ch->channel_data;
  SLIST_REMOVE(&s_http_chd, chd, mg_rpc_channel_http_data, next);
  free(chd->origin);
  memset(chd, 0, sizeof(*chd));
  memset(ch, 0, sizeof(*ch));
  free(chd);
  free(ch);
}

static bool mg_rpc_channel_http_send_frame(struct mg_rpc_channel *ch,
                                           const struct mg_str f) {
  struct mg_rpc_channel_http_data *chd = ch->channel_data;
  if (!nc_is_valid(ch)) {
    return false;
  }
  struct mg_connection *nc = chd->nc;

  int code = 200;
  struct mg_str body;
  if (chd->is_rest) {
    struct json_token result_tok = JSON_INVALID_TOKEN;
    struct json_token error_tok = JSON_INVALID_TOKEN;
    json_scanf(f.p, f.len, "{result: %T, error: %T}", &result_tok, &error_tok);
    if (error_tok.len != 0) {
      int error_code = 0;
      json_scanf(error_tok.ptr, error_tok.len, "{code: %d}", &error_code);
      code = (error_code == 403 ? 403 : (error_code == 404 ? 404 : 500));
      body = mg_mk_str_n(error_tok.ptr, error_tok.len);
    } else {
      body = mg_mk_str_n(result_tok.ptr, result_tok.len);
    }
  } else {
    body = f;
  }
  send_head(chd, code, body.len + 2);
  mg_send(nc, body.p, body.len);
  mg_send(nc, "\r\n", 2);
  mgos_http_response_done(nc, !chd->is_keep_alive /* close */);

  if (!chd->is_keep_alive) chd->nc = NULL;

  /*
   * Schedule a callback which will emit SENT and CLOSED events. mg_rpc expects
   * those to be emitted asynchronously, therefore we can't emit them right
   * here.
   */
  mgos_invoke_cb(mg_rpc_channel_http_frame_sent, ch, false /* from_isr */);

  return true;
}

static void ch_start_request(struct mg_rpc_channel_http_data *chd,
                             struct mg_connection *nc,
                             struct mg_http_message *hm, bool is_rest) {
  chd->nc = nc;
  chd->nc_id = nc->id;
  chd->hm = hm;
  chd->is_rest = is_rest;
  chd->is_keep_alive = mgos_http_header_is(hm, "Connection", "keep-alive");
  const struct mg7_str *origin = mg_http_get_header(hm, "Origin");
  free(chd->origin);
  chd->origin = NULL;
  if (origin != NULL && origin->len > 0 && origin->len <= MAX_ORIGIN_LEN) {
    chd->origin = (char *) mg_strdup_nul(mgos_str(*origin)).p;
  }
}

/* Note: channel is always destroyed asynchronously, chd is still valid. */
static void ch_request_handled(struct mg_rpc_channel_http_data *chd) {
  chd->hm = NULL;
}

void mg_rpc_channel_http_recd_frame(struct mg_connection *nc,
                                    struct mg_http_message *hm,
                                    struct mg_rpc_channel *ch,
                                    const struct mg_str frame) {
  struct mg_rpc_channel_http_data *chd = ch->channel_data;
  ch_start_request(chd, nc, hm, false /* is_rest */);

  if (!chd->is_open) {
    chd->is_open = true;
    ch->ev_handler(ch, MG_RPC_CHANNEL_OPEN, NULL);
  }
  ch->ev_handler(ch, MG_RPC_CHANNEL_FRAME_RECD, (void *) &frame);
  ch_request_handled(chd);
}

void mg_rpc_channel_http_recd_parsed_frame(struct mg_connection *nc,
                                           struct mg_http_message *hm,
                                           struct mg_rpc_channel *ch,
                                           const struct mg_str method,
                                           const struct mg_str args) {
  struct mg_rpc_channel_http_data *chd = ch->channel_data;
  ch_start_request(chd, nc, hm, true /* is_rest */);

  const struct mg_str http_method = mgos_str(hm->method);
  if (mg_vcasecmp(&http_method, "OPTIONS") == 0) {
    // CORS check.
    send_head(chd, 200, 0);
    mgos_http_response_done(nc, !chd->is_keep_alive /* close */);
    ch_request_handled(chd);
    if (!chd->is_keep_alive) {
      chd->nc = NULL;
      close_ch(ch);
    }
    return;
  }

  /* Prepare "parsed" frame */
  struct mg_rpc_frame frame = {0};
  char ids[16];
  snprintf(ids, sizeof(ids), "%lu", (unsigned long) rand());
  frame.method = method;
  frame.id = mg_mk_str(ids);

  struct mbuf args_mb;
  mbuf_init(&args_mb, 0);
  if (mg_vcasecmp(&http_method, "GET") == 0 && args.len == 0 &&
      hm->query.len > 0) {
    // Construct args from query string.
    bool first = true;
    mbuf_append(&args_mb, "{", 1);
    struct mg_str qs = mgos_str(hm->query), k, v;
    while ((qs = mg_next_query_string_entry_n(qs, &k, &v)).p != NULL) {
      if (!mgos_http_url_decode(&k) || !mgos_http_url_decode(&v)) {
        break;
      }
      if (first) {
        mbuf_append(&args_mb, "\"", 1);
      } else {
        mbuf_append(&args_mb, ",\"", 2);
      }
      mbuf_append(&args_mb, k.p, k.len);
      mbuf_append(&args_mb, "\":", 2);
      mbuf_append(&args_mb, v.p, v.len);
      first = false;
    }
    mbuf_append(&args_mb, "}", 1);
    mbuf_trim(&args_mb);
    frame.args = mg_mk_str_n(args_mb.buf, args_mb.len);
  } else {
    frame.args = args;
  }

  /* "Open" the channel and send the frame */
  if (!chd->is_open) {
    chd->is_open = true;
    ch->ev_handler(ch, MG_RPC_CHANNEL_OPEN, NULL);
  }

  ch->ev_handler(ch, MG_RPC_CHANNEL_FRAME_RECD_PARSED, &frame);
  mbuf_free(&args_mb);
  ch_request_handled(chd);
}

struct mg_rpc_channel *mg_rpc_channel_http(struct mg_connection *nc,
                                           const char *default_auth_domain,
                                           const char *default_auth_file,
                                           bool *is_new) {
  struct mg_rpc_channel *ch = NULL;
  struct mg_rpc_channel_http_data *chd, *chdt;
  SLIST_FOREACH_SAFE(chd, &s_http_chd, next, chdt) {
    if (chd->nc == nc && chd->nc_id == nc->id && !chd->closing) {
      ch = chd->ch;
    } else {
      // Close channels for which connections may have been closed.
      nc_is_valid(chd->ch);
    }
  }

  if (ch == NULL) {
    ch = (struct mg_rpc_channel *) calloc(1, sizeof(*ch));
    if (ch == NULL) return NULL;
    *is_new = true;
  } else {
    *is_new = false;
  }

  ch->ch_connect = mg_rpc_channel_http_ch_connect;
  ch->send_frame = mg_rpc_channel_http_send_frame;
  ch->ch_close = mg_rpc_channel_http_ch_close;
  ch->ch_destroy = mg_rpc_channel_http_ch_destroy;
  ch->get_type = mg_rpc_channel_http_get_type;
  ch->is_persistent = mg_rpc_channel_false;
  // No broadcasts here, it's a request-response channel.
  ch->is_broadcast_enabled = mg_rpc_channel_false;
  ch->get_authn_info = mg_rpc_channel_http_get_authn_info;
  ch->send_not_authorized = mg_rpc_channel_http_send_not_authorized;
  ch->get_info = mg_rpc_channel_http_get_info;

  if (*is_new) {
    chd = (struct mg_rpc_channel_http_data *) calloc(1, sizeof(*chd));
  } else {
    chd = ch->channel_data;
  }

  chd->default_auth_domain = default_auth_domain;
  chd->default_auth_file = default_auth_file;
  chd->mgr = nc->mgr;
  chd->nc = nc;
  chd->nc_id = nc->id;
  ch->channel_data = chd;
  chd->ch = ch;

  if (*is_new) {
    SLIST_INSERT_HEAD(&s_http_chd, chd, next);
  }

  return ch;
}

#endif /* defined(MGOS_HAVE_HTTP_SERVER) && MGOS_ENABLE_RPC_CHANNEL_HTTP */
