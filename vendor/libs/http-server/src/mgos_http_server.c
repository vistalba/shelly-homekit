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

#include "mgos_http_server.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common/cs_dbg.h"
#include "common/json_utils.h"
#include "common/queue.h"
#include "common/str_util.h"

#include "mgos_config_util.h"
#ifdef MGOS_HAVE_DNS_SD
#include "mgos_dns_sd.h"
#endif
#include "mgos_hal.h"
#include "mgos_init.h"
#include "mgos_mongoose.h"
#include "mgos_net.h"
#include "mgos_ro_vars.h"
#include "mgos_sys_config.h"
#include "mgos_system.h"
#include "mgos_time.h"
#include "mgos_utils.h"

/* Maximum size of a request that has to be buffered as a whole. */
#ifndef MGOS_HTTP_MAX_REQUEST_SIZE
#if CS_PLATFORM == CS_P_ESP8266
#define MGOS_HTTP_MAX_REQUEST_SIZE 4096
#else
#define MGOS_HTTP_MAX_REQUEST_SIZE 16384
#endif
#endif

/* Maximum size of headers of one part of a multipart request. */
#define MAX_PART_HEADERS_SIZE 1024
/* RFC 2046 limits boundary to 70 characters. */
#define MAX_BOUNDARY_LEN 70

/* Flags in the per-connection data, the end is used by Mongoose. */
#define CONN_FLAGS(c) ((c)->data[0])
#define CONN_F_RESTART (1 << 0)

struct endpoint {
  char *uri;
  mgos_http_handler_t handler;
  struct mgos_http_endpoint_opts opts;
  SLIST_ENTRY(endpoint) next;
};

static SLIST_HEAD(s_endpoints, endpoint) s_endpoints;
static struct mg_connection *s_listen_conn;

static void mgos_http_ev(struct mg_connection *c, int ev, void *ev_data);

static struct endpoint *find_endpoint(struct mg_str uri) {
  struct endpoint *ep, *res = NULL;
  size_t max_matched = 0;
  SLIST_FOREACH(ep, &s_endpoints, next) {
    const size_t matched = mg_match_prefix_n(mg_mk_str(ep->uri), uri);
    if (matched > max_matched) {
      max_matched = matched;
      res = ep;
    }
  }
  return res;
}

static bool check_auth(struct mg_connection *c, struct mg_http_message *hm,
                       const struct endpoint *ep) {
  if (mgos_http_is_authorized(hm, ep->opts.auth_domain, ep->opts.auth_file,
                              ep->opts.auth_algo, NULL)) {
    return true;
  }
  mgos_http_send_auth_request(c, ep->opts.auth_domain, ep->opts.auth_algo,
                              NULL);
  return false;
}

/*
 * Protection from web sites that user has open in the browser. They can send
 * requests to devices in the local network.
 */

static struct mg_str get_header(struct mg_http_message *hm, const char *name) {
  const struct mg7_str *h = mg_http_get_header(hm, name);
  return (h != NULL ? mgos_str(*h) : mg_mk_str_n(NULL, 0));
}

static bool has_suffix(struct mg_str s, struct mg_str suffix) {
  if (s.len <= suffix.len) return false;
  return mg_strcasecmp(mg_mk_str_n(s.p + s.len - suffix.len, suffix.len),
                       suffix) == 0;
}

/* http://host:port/path -> host:port */
static struct mg_str get_url_host(struct mg_str url) {
  const char *p = mg_strstr(url, mg_mk_str("://"));
  if (p == NULL) return mg_mk_str_n(NULL, 0);
  p += 3;
  struct mg_str res = mg_mk_str_n(p, url.p + url.len - p);
  p = mg_strchr(res, '/');
  if (p != NULL) res.len = p - res.p;
  return res;
}

static struct mg_str strip_port(struct mg_str host) {
  size_t i = host.len;
  while (i > 0 && isdigit((unsigned char) host.p[i - 1])) i--;
  if (i > 0 && host.p[i - 1] == ':') host.len = i - 1;
  if (host.len > 0 && host.p[host.len - 1] == '.') host.len--;
  return host;
}

static bool is_configured_host(struct mg_str host) {
  struct mg_str list = mg_mk_str(mgos_sys_config_get_http_allowed_hosts()), e;
  if (host.len == 0) return false;
  while ((list = mg_next_comma_list_entry_n(list, &e, NULL)).p != NULL) {
    e = mg_strstrip(e);
    if (e.len > 2 && e.p[0] == '*' && e.p[1] == '.') {
      if (has_suffix(host, mg_mk_str_n(e.p + 1, e.len - 1))) return true;
    } else if (mg_strcasecmp(host, e) == 0) {
      return true;
    }
  }
  return false;
}

/*
 * Names that only exist in local networks. Owner of any other name can make
 * it point to our address and thus make browser think that their web site and
 * this device are the same ("DNS rebinding").
 */
static bool is_local_host(struct mg_str host) {
  static const char *const suffixes[] = {
      ".local", ".lan",  ".home",      ".home.arpa", ".internal",
      ".intra", ".corp", ".localdomain", ".private", ".fritz.box",
  };
  if (host.len == 0 || host.p[0] == '[') return true; /* None or IPv6 */
  if (mg_strchr(host, '.') == NULL) return true;
  size_t i = 0;
  while (i < host.len &&
         (host.p[i] == '.' || isdigit((unsigned char) host.p[i]))) {
    i++;
  }
  if (i == host.len) return true; /* IPv4 */
  for (i = 0; i < ARRAY_SIZE(suffixes); i++) {
    if (has_suffix(host, mg_mk_str(suffixes[i]))) return true;
  }
  return false;
}

/* Does this GET request do something, other than returning information? */
static bool is_action(struct mg_str uri) {
  static const char *const safe[] = {"Get", "List", "Ping", "Describe",
                                     "Status"};
  if (mg_str_starts_with(uri, mg_mk_str("/update/"))) return true;
  if (!mg_str_starts_with(uri, mg_mk_str("/rpc/"))) return false;
  const char *p = uri.p + uri.len;
  while (p[-1] != '.' && p[-1] != '/') p--;
  const struct mg_str method = mg_mk_str_n(p, uri.p + uri.len - p);
  for (size_t i = 0; i < ARRAY_SIZE(safe); i++) {
    if (mg_str_starts_with(method, mg_mk_str(safe[i]))) return false;
  }
  return true;
}

/*
 * Basic information that is available without a password too. Tools that run
 * in the browser use it to find devices.
 */
static bool is_public(struct mg_http_message *hm) {
  const struct mg_str uri = mgos_str(hm->uri);
  /* Any method can be called via WebSocket, no matter what the URI is. */
  return mg_vcmp(&uri, "/rpc/Shelly.GetInfo") == 0 &&
         mg_http_get_header(hm, "Upgrade") == NULL &&
         mg_http_get_header(hm, "Sec-WebSocket-Key") == NULL;
}

/* Returns NULL if request is ok or an explanation if it is not. */
static const char *check_source(struct mg_http_message *hm) {
  const struct mg_str host = get_header(hm, "Host");
  const struct mg_str origin = get_header(hm, "Origin");
  const struct mg_str method = mgos_str(hm->method);
  if (is_public(hm)) return NULL;
  if (origin.len > 0) {
    /* Always present in WebSocket and cross-origin POST requests. */
    const struct mg_str oh = get_url_host(origin);
    if (is_configured_host(strip_port(oh))) return NULL;
    if (oh.len == 0 || mg_strcasecmp(oh, host) != 0) {
      return "Requests from other web sites are not allowed";
    }
  } else if (mg_vcasecmp(&method, "GET") == 0 && is_action(mgos_str(hm->uri)) &&
             mg_str_starts_with(get_header(hm, "User-Agent"),
                                mg_mk_str("Mozilla/"))) {
    /*
     * Browsers do not say where a link, an image, etc. come from except here,
     * and web sites can turn that off too.
     */
    const struct mg_str rh = get_url_host(get_header(hm, "Referer"));
    if (rh.len == 0 || (mg_strcasecmp(rh, host) != 0 &&
                        !is_configured_host(strip_port(rh)))) {
      return "Not allowed as a link, use POST";
    }
  }
  /* With a password there is no need to be strict about names. */
  if (!mgos_conf_str_empty(mgos_sys_config_get_http_auth_file())) return NULL;
  const struct mg_str hn = strip_port(host);
  if (is_local_host(hn) || is_configured_host(hn)) return NULL;
  return "Unknown host name. Use IP address of the device, set a password or "
         "add the name to http.allowed_hosts";
}

/*
 * If we respond to a request before it was received completely and close the
 * connection, client is likely to get an error instead of our response.
 * So we receive the rest and throw it away. Within reason.
 */

#define DISCARD_IDLE_TIMEOUT 5 /* seconds */
#define DISCARD_MAX_TIME 60    /* seconds */

struct discard_ctx {
  size_t remaining;
  double started, last_read;
};

static void discard_ev(struct mg_connection *c, int ev, void *ev_data) {
  struct discard_ctx *ctx = (struct discard_ctx *) c->fn_data;
  const double now = mgos_uptime();
  if (ev == MG_EV_READ) {
    ctx->remaining -= MIN(ctx->remaining, c->recv.len);
    ctx->last_read = now;
    c->recv.len = 0;
    if (ctx->remaining == 0) c->is_draining = 1;
  } else if (ev == MG_EV_POLL) {
    if (now - ctx->last_read > DISCARD_IDLE_TIMEOUT ||
        now - ctx->started > DISCARD_MAX_TIME) {
      c->is_draining = 1;
    }
  } else if (ev == MG_EV_CLOSE) {
    free(ctx);
    c->fn_data = NULL;
    if (CONN_FLAGS(c) & CONN_F_RESTART) mgos_system_restart();
  }
  (void) ev_data;
}

/* `remaining` is the number of bytes that have not been received yet. */
static void discard_request(struct mg_connection *c, size_t remaining) {
  struct discard_ctx *ctx = NULL;
  if (remaining > 0) ctx = (struct discard_ctx *) calloc(1, sizeof(*ctx));
  c->is_draining = (ctx == NULL);
  c->recv.len = 0;
  if (ctx == NULL) return;
  ctx->remaining = remaining;
  ctx->started = ctx->last_read = mgos_uptime();
  c->fn = discard_ev;
  c->fn_data = ctx;
}

/* Streaming parser of multipart/form-data. */

enum mp_state {
  MP_STATE_BOUNDARY, /* Looking for a delimiter, data before it is ignored. */
  MP_STATE_AFTER_BOUNDARY,
  MP_STATE_HEADERS,
  MP_STATE_DATA,
  MP_STATE_DONE,
};

struct mp_ctx {
  enum mp_state state;
  mgos_http_handler_t handler;
  void *handler_arg;
  struct mgos_http_part part;
  char *var_name;
  char *file_name;
  size_t remaining; /* Number of bytes that have not been received yet. */
  bool started;
  size_t delim_len;
  char delim[4 + MAX_BOUNDARY_LEN + 1]; /* \r\n--boundary */
};

static void mp_reset_part(struct mp_ctx *ctx) {
  free(ctx->var_name);
  free(ctx->file_name);
  ctx->var_name = ctx->file_name = NULL;
  ctx->part.var_name = ctx->part.file_name = ctx->part.data =
      mg_mk_str_n(NULL, 0);
}

static void mp_call(struct mg_connection *c, struct mp_ctx *ctx, int ev,
                    struct mg_str data, bool ok) {
  ctx->part.data = data;
  ctx->part.ok = ok;
  ctx->handler(c, ev, &ctx->part, ctx->handler_arg);
}

static char *mp_get_param(struct mg_str h, const char *name) {
  struct mg_str v = mgos_str(
      mg_http_get_header_var(mgos_str7(h), mgos_str7(mg_mk_str(name))));
  return (char *) mg_strdup_nul(v).p;
}

static bool mp_parse_headers(struct mp_ctx *ctx, struct mg_str h) {
  static const char cd[] = "Content-Disposition:";
  mp_reset_part(ctx);
  while (h.len > 0) {
    const char *eol = mg_strchr(h, '\n');
    struct mg_str line = mg_mk_str_n(h.p, (eol != NULL ? (size_t)(eol - h.p)
                                                       : h.len));
    h.p += line.len;
    h.len -= line.len;
    if (h.len > 0) {
      h.p++;
      h.len--;
    }
    line = mg_strstrip(line);
    if (line.len < sizeof(cd) - 1 ||
        mg_ncasecmp(line.p, cd, sizeof(cd) - 1) != 0) {
      continue;
    }
    /* Leading space makes sure "name" does not match "filename". */
    ctx->var_name = mp_get_param(line, " name");
    ctx->file_name = mp_get_param(line, "filename");
    ctx->part.var_name = mg_mk_str(ctx->var_name);
    ctx->part.file_name = mg_mk_str(ctx->file_name);
  }
  return true;
}

/*
 * Processes a chunk of data. Returns number of bytes consumed. Sets
 * is_draining or is_closing on error.
 */
static size_t mp_process(struct mg_connection *c, struct mp_ctx *ctx,
                         struct mg_str d) {
  switch (ctx->state) {
    case MP_STATE_BOUNDARY: {
      /* The very first delimiter is not preceded by a line break. */
      const struct mg_str delim =
          mg_mk_str_n(ctx->delim + 2, ctx->delim_len - 2);
      const char *p = mg_strstr(d, delim);
      if (p == NULL) {
        return (d.len >= delim.len ? d.len - (delim.len - 1) : 0);
      }
      ctx->state = MP_STATE_AFTER_BOUNDARY;
      return (p - d.p) + delim.len;
    }
    case MP_STATE_AFTER_BOUNDARY: {
      if (d.len < 2) return 0;
      if (memcmp(d.p, "--", 2) == 0) {
        ctx->state = MP_STATE_DONE;
      } else if (memcmp(d.p, "\r\n", 2) == 0) {
        ctx->state = MP_STATE_HEADERS;
      } else {
        LOG(LL_ERROR, ("%p Invalid multipart data", c));
        c->is_closing = 1;
      }
      return 2;
    }
    case MP_STATE_HEADERS: {
      /* Can be empty, in which case there is only a line break. */
      size_t hlen = 0;
      if (d.len >= 2 && memcmp(d.p, "\r\n", 2) == 0) {
        hlen = 2;
      } else {
        const char *p = mg_strstr(d, mg_mk_str("\r\n\r\n"));
        if (p != NULL) {
          hlen = (p - d.p) + 4;
        } else if (d.len >= MAX_PART_HEADERS_SIZE) {
          LOG(LL_ERROR, ("%p Part headers are too long", c));
          c->is_closing = 1;
        }
      }
      if (hlen == 0) return 0;
      mp_parse_headers(ctx, mg_mk_str_n(d.p, hlen));
      ctx->state = MP_STATE_DATA;
      mp_call(c, ctx, MGOS_HTTP_EV_PART_BEGIN, mg_mk_str_n(NULL, 0), true);
      return hlen;
    }
    case MP_STATE_DATA: {
      const char *p = mg_strstr(d, mg_mk_str_n(ctx->delim, ctx->delim_len));
      if (p != NULL) {
        const size_t len = p - d.p;
        if (len > 0) {
          mp_call(c, ctx, MGOS_HTTP_EV_PART_DATA, mg_mk_str_n(d.p, len), true);
        }
        ctx->state = MP_STATE_AFTER_BOUNDARY;
        mp_call(c, ctx, MGOS_HTTP_EV_PART_END, mg_mk_str_n(NULL, 0), true);
        return len + ctx->delim_len;
      }
      /* Keep what can be the beginning of a delimiter. */
      if (d.len < ctx->delim_len) return 0;
      const size_t len = d.len - (ctx->delim_len - 1);
      mp_call(c, ctx, MGOS_HTTP_EV_PART_DATA, mg_mk_str_n(d.p, len), true);
      return len;
    }
    case MP_STATE_DONE:
      break;
  }
  return d.len; /* Epilogue, ignored. */
}

static void mp_abort(struct mg_connection *c, struct mp_ctx *ctx) {
  const enum mp_state state = ctx->state;
  if (state == MP_STATE_DONE) return;
  ctx->state = MP_STATE_DONE;
  if (state == MP_STATE_DATA) {
    mp_call(c, ctx, MGOS_HTTP_EV_PART_END, mg_mk_str_n(NULL, 0), false);
  }
  mp_call(c, ctx, MGOS_HTTP_EV_MULTIPART_END, mg_mk_str_n(NULL, 0), false);
}

static void mp_free(struct mp_ctx *ctx) {
  mp_reset_part(ctx);
  free(ctx);
}

static void mp_read(struct mg_connection *c, struct mp_ctx *ctx, size_t len) {
  size_t consumed = 0;
  /* First chunk has been received together with the headers. */
  if (ctx->started) ctx->remaining -= MIN(ctx->remaining, len);
  ctx->started = true;
  while (consumed < c->recv.len && !c->is_closing && !c->is_draining &&
         ctx->state != MP_STATE_DONE) {
    const enum mp_state state = ctx->state;
    const size_t n = mp_process(
        c, ctx,
        mg_mk_str_n((const char *) c->recv.buf + consumed,
                    c->recv.len - consumed));
    consumed += n;
    if (n == 0 && ctx->state == state) break; /* Need more data. */
  }
  if (c->is_closing) return;
  if (ctx->state == MP_STATE_DONE) {
    mp_call(c, ctx, MGOS_HTTP_EV_MULTIPART_END, mg_mk_str_n(NULL, 0), true);
  } else if (c->is_draining) {
    /* Handler has responded already, usually because of an error. */
    mp_abort(c, ctx);
  } else {
    mg_iobuf_del(&c->recv, 0, consumed);
    return;
  }
  /* Restart must happen even if client does not close the connection. */
  const size_t remaining = ctx->remaining;
  c->fn = mgos_http_ev;
  c->fn_data = NULL;
  mp_free(ctx);
  if (c->is_draining) {
    discard_request(c, remaining);
  } else {
    c->recv.len = 0;
  }
}

static void mp_ev(struct mg_connection *c, int ev, void *ev_data) {
  struct mp_ctx *ctx = (struct mp_ctx *) c->fn_data;
  if (ev == MG_EV_READ) {
    mp_read(c, ctx, (size_t) *((long *) ev_data));
  } else if (ev == MG_EV_CLOSE) {
    mp_abort(c, ctx);
    mp_free(ctx);
    c->fn_data = NULL;
    if (CONN_FLAGS(c) & CONN_F_RESTART) mgos_system_restart();
  }
}

size_t mgos_http_get_multipart_size(const struct mg_connection *c) {
  if (c->fn != mp_ev) return 0;
  return c->recv.len + ((const struct mp_ctx *) c->fn_data)->remaining;
}

/* Number of body bytes that we have not received yet. */
static size_t get_remaining(const struct mg_connection *c,
                            struct mg_http_message *hm) {
  const size_t received =
      (const char *) c->recv.buf + c->recv.len - hm->body.buf;
  if (mg_http_get_header(hm, "Content-Length") == NULL) return 0;
  return (hm->body.len > received ? hm->body.len - received : 0);
}

/* Rejects a request without processing the rest of it. */
static void reject(struct mg_connection *c, struct mg_http_message *hm,
                   int code, const char *msg) {
  const size_t remaining = get_remaining(c, hm);
  mgos_http_send_error(c, code, msg);
  /* This also makes Mongoose stop processing. */
  discard_request(c, remaining);
}

static struct mp_ctx *mp_create(struct mg_str content_type) {
  struct mg_str b = mgos_str(mg_http_get_header_var(
      mgos_str7(content_type), mgos_str7(mg_mk_str("boundary"))));
  if (b.len == 0 || b.len > MAX_BOUNDARY_LEN) return NULL;
  struct mp_ctx *ctx = (struct mp_ctx *) calloc(1, sizeof(*ctx));
  if (ctx == NULL) return NULL;
  ctx->delim_len = snprintf(ctx->delim, sizeof(ctx->delim), "\r\n--%.*s",
                            (int) b.len, b.p);
  return ctx;
}

/* Request headers have been received, body may still be on its way. */
static void handle_headers(struct mg_connection *c,
                           struct mg_http_message *hm) {
  static const char mpfd[] = "multipart/form-data";
  const struct mg7_str *cth = mg_http_get_header(hm, "Content-Type");
  const struct mg_str ct =
      (cth != NULL ? mgos_str(*cth) : mg_mk_str_n(NULL, 0));
  const struct mg_str uri = mgos_str(hm->uri);
  const char *msg = check_source(hm);
  if (msg != NULL) {
    const struct mg_str host = get_header(hm, "Host");
    const struct mg_str origin = get_header(hm, "Origin");
    LOG(LL_ERROR, ("%p %.*s %s (host %.*s, origin %.*s)", c, (int) uri.len,
                   uri.p, msg, (int) host.len, host.p, (int) origin.len,
                   origin.p));
    reject(c, hm, 403, msg);
    return;
  }
  if (ct.len < sizeof(mpfd) - 1 ||
      mg_ncasecmp(ct.p, mpfd, sizeof(mpfd) - 1) != 0) {
    /* If length is not specified, body.len is set to maximum. */
    if (mg_http_get_header(hm, "Content-Length") != NULL &&
        hm->body.len > MGOS_HTTP_MAX_REQUEST_SIZE) {
      LOG(LL_ERROR, ("%p %.*s Request too long (%lu)", c, (int) uri.len, uri.p,
                     (unsigned long) hm->body.len));
      reject(c, hm, 413, NULL);
    }
    return;
  }
  const struct endpoint *ep = find_endpoint(uri);
  if (ep == NULL || !ep->opts.multipart) {
    reject(c, hm, 404, NULL);
    return;
  }
  LOG(LL_INFO, ("%p %.*s %.*s", c, (int) hm->method.len, hm->method.buf,
                (int) uri.len, uri.p));
  const size_t remaining = get_remaining(c, hm);
  if (!check_auth(c, hm, ep)) {
    discard_request(c, remaining);
    return;
  }
  struct mp_ctx *ctx = mp_create(ct);
  if (ctx == NULL) {
    reject(c, hm, 400, NULL);
    return;
  }
  ctx->remaining = remaining;
  ctx->handler = ep->handler;
  ctx->handler_arg = ep->opts.user_data;
  if (mgos_http_header_is(hm, "Expect", "100-continue")) {
    mg_printf(c, "HTTP/1.1 100 Continue\r\n\r\n");
  }
  /*
   * Take over the connection. As we remove the headers from the buffer,
   * Mongoose detaches its HTTP handler. Data that is already there will be
   * processed as soon as we return: current event is passed on to mp_ev().
   */
  c->fn = mp_ev;
  c->fn_data = ctx;
  mg_iobuf_del(&c->recv, 0, hm->body.buf - (char *) c->recv.buf);
}

static void handle_request(struct mg_connection *c,
                           struct mg_http_message *hm) {
  const struct mg_str uri = mgos_str(hm->uri);
  LOG(LL_INFO, ("%p %.*s %.*s", c, (int) hm->method.len, hm->method.buf,
                (int) uri.len, uri.p));
  const struct endpoint *ep = find_endpoint(uri);
  if (ep == NULL) {
    mgos_http_send_error(c, 404, NULL);
    return;
  }
  if (!check_auth(c, hm, ep)) return;
  ep->handler(c, MG_EV_HTTP_MSG, hm, ep->opts.user_data);
}

static void mgos_http_ev(struct mg_connection *c, int ev, void *ev_data) {
  switch (ev) {
    case MG_EV_ACCEPT: {
      char addr[32];
      LOG(LL_INFO, ("%p HTTP connection from %s", c,
                    mgos_mongoose_addr_to_str(&c->rem, true, addr,
                                              sizeof(addr))));
      break;
    }
    case MG_EV_HTTP_HDRS:
      handle_headers(c, (struct mg_http_message *) ev_data);
      break;
    case MG_EV_HTTP_MSG:
      handle_request(c, (struct mg_http_message *) ev_data);
      break;
    case MG_EV_ERROR:
      LOG(LL_ERROR, ("%p HTTP error: %s", c, (const char *) ev_data));
      break;
    case MG_EV_CLOSE:
      if (c == s_listen_conn) s_listen_conn = NULL;
      /* If we've sent the reply and should reboot, reboot. */
      if (CONN_FLAGS(c) & CONN_F_RESTART) mgos_system_restart();
      break;
  }
}

void mgos_http_server_restart_on_close(struct mg_connection *c) {
  CONN_FLAGS(c) |= CONN_F_RESTART;
}

#if MGOS_ENABLE_WEB_CONFIG

#define JSON_HEADERS "Connection: close\r\nContent-Type: application/json\r\n"

static void send_cfg(const void *cfg, const struct mgos_conf_entry *schema,
                     struct mg_http_message *hm, struct mg_connection *c) {
  struct mbuf mb;
  mbuf_init(&mb, 0);
  const struct mg_str query = mgos_str(hm->query);
  const bool pretty = (mg_vcmp(&query, "pretty") == 0);
  mgos_conf_emit_cb(cfg, NULL, schema, pretty, &mb, NULL, NULL);
  mgos_http_send_head(c, 200, JSON_HEADERS, mb.len);
  mg_send(c, mb.buf, mb.len);
  mbuf_free(&mb);
}

static void conf_handler(struct mg_connection *c, int ev, void *ev_data,
                         void *user_data) {
  struct mg_http_message *hm = (struct mg_http_message *) ev_data;
  if (ev != MG_EV_HTTP_MSG) return;
  const struct mg_str uri = mgos_str(hm->uri);
  char *msg = NULL;
  int status = -1;
  bool sent = false;
  if (mg_vcmp(&uri, "/conf/defaults") == 0) {
    struct mgos_config cfg;
    if (load_config_defaults(&cfg)) {
      send_cfg(&cfg, mgos_config_schema(), hm, c);
      mgos_conf_free(mgos_config_schema(), &cfg);
      sent = true;
    }
  } else if (mg_vcmp(&uri, "/conf/current") == 0) {
    send_cfg(&mgos_sys_config, mgos_config_schema(), hm, c);
    sent = true;
  } else if (mg_vcmp(&uri, "/conf/save") == 0) {
    struct mgos_config tmp;
    memset(&tmp, 0, sizeof(tmp));
    if (load_config_defaults(&tmp)) {
      char *acl_copy = (tmp.conf_acl == NULL ? NULL : strdup(tmp.conf_acl));
      if (mgos_conf_parse(mgos_str(hm->body), acl_copy, mgos_config_schema(),
                          &tmp)) {
        status = (save_cfg(&tmp, &msg) ? 0 : -10);
      } else {
        status = -11;
      }
      free(acl_copy);
    } else {
      status = -10;
    }
    mgos_conf_free(mgos_config_schema(), &tmp);
    if (status == 0) mgos_http_server_restart_on_close(c);
  } else if (mg_vcmp(&uri, "/conf/reset") == 0) {
    struct stat st;
    status = (stat(CONF_USER_FILE, &st) == 0 ? remove(CONF_USER_FILE) : 0);
    if (status == 0) mgos_http_server_restart_on_close(c);
  }
  if (!sent) {
    struct mbuf jsmb;
    struct json_out jsout = JSON_OUT_MBUF(&jsmb);
    mbuf_init(&jsmb, 0);
    if (status != 0) {
      if (msg != NULL) {
        json_printf(&jsout, "{status: %d, message: %Q}", status, msg);
      } else {
        json_printf(&jsout, "{status: %d}", status);
      }
      LOG(LL_ERROR, ("Error: %.*s", (int) jsmb.len, jsmb.buf));
    }
    mgos_http_send_head(c, (status == 0 ? 200 : 500), JSON_HEADERS, jsmb.len);
    mg_send(c, jsmb.buf, jsmb.len);
    mbuf_free(&jsmb);
  }
  mgos_http_response_done(c, true /* close */);
  free(msg);
  (void) user_data;
}

static void reboot_handler(struct mg_connection *c, int ev, void *ev_data,
                           void *user_data) {
  if (ev != MG_EV_HTTP_MSG) return;
  LOG(LL_DEBUG, ("Reboot requested"));
  mgos_http_send_head(c, 200, JSON_HEADERS, 0);
  mgos_http_server_restart_on_close(c);
  mgos_http_response_done(c, true /* close */);
  (void) ev_data;
  (void) user_data;
}

static void ro_vars_handler(struct mg_connection *c, int ev, void *ev_data,
                            void *user_data) {
  if (ev != MG_EV_HTTP_MSG) return;
  send_cfg(&mgos_sys_ro_vars, mgos_ro_vars_schema(),
           (struct mg_http_message *) ev_data, c);
  mgos_http_response_done(c, true /* close */);
  (void) user_data;
}
#endif /* MGOS_ENABLE_WEB_CONFIG */

#if MGOS_ENABLE_FILE_UPLOAD
static void upload_handler(struct mg_connection *c, int ev, void *ev_data,
                           void *user_data) {
  struct mgos_http_part *part = (struct mgos_http_part *) ev_data;
  FILE *fp = NULL;
  switch (ev) {
    case MG_EV_HTTP_MSG:
      mgos_http_send_error(c, 400, NULL);
      break;
    case MGOS_HTTP_EV_PART_BEGIN: {
      const struct mg_str fn = part->file_name;
      if (fn.len == 0) break;
      if (!mgos_conf_check_access(fn, mgos_sys_config_get_http_upload_acl())) {
        LOG(LL_ERROR, ("%p Not allowed to upload %.*s", c, (int) fn.len, fn.p));
        mgos_http_send_error(c, 403, NULL);
        break;
      }
      fp = fopen(fn.p, "wb");
      if (fp == NULL) {
        LOG(LL_ERROR, ("%p Failed to open %.*s", c, (int) fn.len, fn.p));
        mgos_http_send_error(c, 500, "Failed to open file");
        break;
      }
      LOG(LL_INFO, ("%p Receiving %.*s", c, (int) fn.len, fn.p));
      part->user_data = fp;
      break;
    }
    case MGOS_HTTP_EV_PART_DATA:
      fp = (FILE *) part->user_data;
      if (fp == NULL) break;
      if (fwrite(part->data.p, 1, part->data.len, fp) != part->data.len) {
        LOG(LL_ERROR, ("%p Failed to write", c));
        fclose(fp);
        part->user_data = NULL;
        mgos_http_send_error(c, 500, "Failed to write file");
      }
      break;
    case MGOS_HTTP_EV_PART_END:
      fp = (FILE *) part->user_data;
      part->user_data = NULL;
      if (fp != NULL) fclose(fp);
      break;
    case MGOS_HTTP_EV_MULTIPART_END:
      if (!part->ok) break;
      mgos_http_send_head(
          c, 200, "Content-Type: text/plain\r\nConnection: close\r\n", 3);
      mg_send(c, "Ok\n", 3);
      mgos_http_response_done(c, true /* close */);
      break;
  }
  (void) user_data;
}
#endif

#ifdef MGOS_HAVE_DNS_SD
static bool add_extra_txt(struct mgos_dns_sd_txt_entry **txt, int *n,
                          const char *extra_txt, char **text_temp) {
  *text_temp = strdup(extra_txt);
  if (*text_temp == NULL) return false;
  const char *p = *text_temp;
  struct mg_str key, val;
  while ((p = mg_next_comma_list_entry(p, &key, &val)) != NULL) {
    ((char *) key.p)[key.len] = '\0';
    ((char *) val.p)[val.len] = '\0';
    *txt = realloc(*txt, ((*n) + 2) * sizeof(**txt));
    if ((*txt) == NULL) return false;
    (*txt)[*n].key = key.p;
    (*txt)[*n].value = val;
    (*n)++;
  }
  return true;
}

void mgos_http_server_publish_dns_sd(const char *extra_txt) {
  static char *s_instance = NULL;
  static uint16_t s_port = 0;
  int n = 0;
  struct mgos_dns_sd_txt_entry *txt = NULL;
#if !MGOS_DNS_SD_HIDE_ADDITIONAL_INFO
  const struct mgos_dns_sd_txt_entry txt_id = {
      .key = "id",
      .value = mg_mk_str(mgos_sys_config_get_device_id()),
  };
  const struct mgos_dns_sd_txt_entry txt_arch = {
      .key = "arch",
      .value = mg_mk_str(mgos_sys_ro_vars_get_arch()),
  };
  const struct mgos_dns_sd_txt_entry txt_app = {
      .key = "app",
      .value = mg_mk_str(MGOS_APP),
  };
  const struct mgos_dns_sd_txt_entry txt_fw_ver = {
      .key = "fw_version",
      .value = mg_mk_str(mgos_sys_ro_vars_get_fw_version()),
  };
  const struct mgos_dns_sd_txt_entry txt_fw_id = {
      .key = "fw_id",
      .value = mg_mk_str(mgos_sys_ro_vars_get_fw_id()),
  };
  txt = realloc(txt, (n + 5 + 1) * sizeof(*txt));
  if (txt == NULL) return;
  txt[n++] = txt_id;
  txt[n++] = txt_arch;
  txt[n++] = txt_app;
  txt[n++] = txt_fw_ver;
  txt[n++] = txt_fw_id;
#endif

  // Append extra labels from config and argument.
  char *extra_txt_temp = NULL, *extra_txt_temp2 = NULL;
  if (mgos_sys_config_get_dns_sd_txt() != NULL) {
    add_extra_txt(&txt, &n, mgos_sys_config_get_dns_sd_txt(), &extra_txt_temp);
  }
  if (extra_txt != NULL) {
    add_extra_txt(&txt, &n, extra_txt, &extra_txt_temp2);
  }
  if (txt != NULL) txt[n].key = NULL;

  // Remove existing endpoint, if any.
  if (s_instance != NULL) {
    mgos_dns_sd_remove_service_instance(s_instance, "_http._tcp", s_port);
    free(s_instance);
    s_instance = NULL;
  }
  // Use instance = host name.
  const char *host_name = mgos_dns_sd_get_host_name();
  if (host_name != NULL) {
    const char *p = strchr(host_name, '.');
    struct mg_str name = mg_strdup_nul(mg_mk_str_n(host_name, p - host_name));
    s_instance = (char *) name.p;
    s_port = mg_ntohs(s_listen_conn->loc.port);
    if (s_instance != NULL) {
      mgos_dns_sd_add_service_instance(s_instance, "_http._tcp", s_port, txt);
    }
  }
  free(extra_txt_temp);
  free(extra_txt_temp2);
  free(txt);
}
#endif /* MGOS_HAVE_DNS_SD */

static struct mg_connection *start_listener(const char *addr) {
  /* Address is either port or IP address and port, optionally with tcp://. */
  char url[64];
  const char *p = strstr(addr, "://");
  if (p != NULL) addr = p + 3;
  if (addr[0] == ':') addr++;
  snprintf(url, sizeof(url), "http://%s%s",
           (strchr(addr, ':') == NULL ? "0.0.0.0:" : ""), addr);
  return mg_http_listen(mgos_get_mgr(), url, mgos_http_ev, NULL);
}

bool mgos_http_server_init(void) {
  if (!mgos_sys_config_get_http_enable()) {
    return true;
  }
  const char *listen_addr = mgos_sys_config_get_http_listen_addr();
  if (listen_addr == NULL) {
    LOG(LL_WARN, ("HTTP Server disabled, listening address is empty"));
    return true; /* At this moment it is just warning */
  }
  if (mgos_sys_config_get_http_ssl_cert() != NULL) {
    LOG(LL_ERROR, ("TLS is not supported by the HTTP server"));
    return false;
  }

  s_listen_conn = start_listener(listen_addr);
  if (s_listen_conn == NULL) {
    LOG(LL_ERROR, ("Error binding to [%s]", listen_addr));
    return false;
  }
  LOG(LL_INFO, ("HTTP server started on [%s]", listen_addr));

#if MGOS_ENABLE_WEB_CONFIG
  mgos_register_http_endpoint("/conf/", conf_handler, NULL);
  mgos_register_http_endpoint("/reboot", reboot_handler, NULL);
  mgos_register_http_endpoint("/ro_vars", ro_vars_handler, NULL);
#endif
#if MGOS_ENABLE_FILE_UPLOAD
  {
    struct mgos_http_endpoint_opts opts = {
        .auth_domain = mgos_sys_config_get_http_auth_domain(),
        .auth_file = mgos_sys_config_get_http_auth_file(),
        .auth_algo = (enum mg_auth_algo) mgos_sys_config_get_http_auth_algo(),
        .multipart = true,
    };
    mgos_register_http_endpoint_opt("/upload", upload_handler, opts);
  }
#endif

#ifdef MGOS_HAVE_DNS_SD
  mgos_http_server_publish_dns_sd(NULL /* extra_txt */);
#endif

  return true;
}

static void set_endpoint_auth(struct endpoint *ep, const char *domain,
                              const char *file, enum mg_auth_algo algo) {
  free((void *) ep->opts.auth_domain);
  free((void *) ep->opts.auth_file);
  ep->opts.auth_domain = (mgos_conf_str_empty(domain) ? NULL : strdup(domain));
  ep->opts.auth_file = (mgos_conf_str_empty(file) ? NULL : strdup(file));
  ep->opts.auth_algo = algo;
}

void mgos_register_http_endpoint_opt(const char *uri_path,
                                     mgos_http_handler_t handler,
                                     struct mgos_http_endpoint_opts opts) {
  struct endpoint *ep = (struct endpoint *) calloc(1, sizeof(*ep));
  if (ep == NULL) return;
  ep->uri = strdup(uri_path);
  ep->handler = handler;
  ep->opts = opts;
  ep->opts.auth_domain = ep->opts.auth_file = NULL;
  set_endpoint_auth(ep, opts.auth_domain, opts.auth_file, opts.auth_algo);
  SLIST_INSERT_HEAD(&s_endpoints, ep, next);
}

void mgos_register_http_endpoint(const char *uri_path,
                                 mgos_http_handler_t handler, void *user_data) {
  struct mgos_http_endpoint_opts opts = {
      .user_data = user_data,
      .auth_domain = mgos_sys_config_get_http_auth_domain(),
      .auth_file = mgos_sys_config_get_http_auth_file(),
      .auth_algo = (enum mg_auth_algo) mgos_sys_config_get_http_auth_algo(),
      .multipart = false,
  };
  mgos_register_http_endpoint_opt(uri_path, handler, opts);
}

void mgos_http_server_set_auth(const char *auth_domain, const char *auth_file,
                               enum mg_auth_algo auth_algo,
                               bool (*skip)(const char *uri_path)) {
  struct endpoint *ep;
  SLIST_FOREACH(ep, &s_endpoints, next) {
    if (skip != NULL && skip(ep->uri)) continue;
    set_endpoint_auth(ep, auth_domain, auth_file, auth_algo);
  }
}

struct mg_connection *mgos_get_sys_http_server(void) {
  return s_listen_conn;
}
