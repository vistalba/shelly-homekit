/*
 * Copyright (c) Shelly-HomeKit Contributors
 * All rights reserved
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "mgos_http_server.h"

#include <stdlib.h>
#include <string.h>

#include "common/cs_dbg.h"
#include "common/mbuf.h"

#include "mgos_event.h"
#include "mgos_hal.h"
#include "mgos_ota.h"
#include "mgos_ota_source.h"
#include "mgos_sys_config.h"
#include "mgos_utils.h"

/*
 * If the updater is not ready to take the data (e.g. it's waiting for the
 * application to wind down), stop reading from the connection once there's this
 * much of it. Also, wait time is not counted as inactivity.
 */
#define MAX_BUFFERED 1024

#define TEXT_HEADERS "Content-Type: text/plain\r\nConnection: close\r\n"

/* A client that uploads an update. Owned by the updater. */
struct mgos_ota_src_ctx {
  struct mg_connection *c; /* NULL if the client is gone. */
  struct mbuf data;        /* Received but not consumed yet. */
  int size;                /* Total size of the request, approximate. */
  bool end_of_data;        /* There will be no more data. */
};

/* Only one update can be running at a time. */
static struct mgos_ota_src_ctx *s_sctx = NULL;

/* State of the request that is being received. */
static struct {
  unsigned long conn_id;
  struct mgos_ota_opts opts; /* From form fields that precede the file. */
  bool in_handler;
  /* Result of the update, if it hasn't been reported yet. */
  int code;
  const char *msg;
} s_req;

static void send_result(struct mg_connection *c, int code, const char *msg) {
  mgos_http_send_head(c, code, TEXT_HEADERS, strlen(msg) + 2);
  mg_send(c, msg, strlen(msg));
  mg_send(c, "\r\n", 2);
  mgos_http_response_done(c, true /* close */);
}

static bool send_pending_result(struct mg_connection *c) {
  if (s_req.conn_id != c->id || s_req.msg == NULL) return false;
  const char *msg = s_req.msg;
  s_req.msg = NULL;
  send_result(c, s_req.code, msg);
  return true;
}

static int http_src_read(struct mgos_ota_src_ctx *sctx, void *buf, int len) {
  int res = mgos_ota_src_read_mbuf(&sctx->data, buf, len);
  if (sctx->c != NULL && sctx->data.len < MAX_BUFFERED) sctx->c->is_full = 0;
  if (res == 0 && sctx->end_of_data) return MGOS_UPD_SRC_END_OF_DATA;
  return res;
}

static int http_src_size(struct mgos_ota_src_ctx *sctx) {
  return sctx->size;
}

static void http_src_close(struct mgos_ota_src_ctx *sctx, int upd_result,
                           const char *status_msg) {
  struct mg_connection *c = sctx->c;
  if (c != NULL) {
    c->is_full = 0;
    s_req.code = (upd_result > 0 ? 200 : 400);
    s_req.msg = status_msg;
    /*
     * Response sent from a handler makes the server discard the rest of the
     * request properly, so leave it for later if we are not in one.
     */
    if (s_req.in_handler) send_pending_result(c);
  }
  if (s_sctx == sctx) s_sctx = NULL;
  mbuf_free(&sctx->data);
  free(sctx);
}

static const struct mgos_ota_src_if s_http_src_if = {
    .read = http_src_read,
    .close = http_src_close,
    .size = http_src_size,
};

static struct mgos_ota_src_ctx *get_sctx(const struct mg_connection *c) {
  return (s_sctx != NULL && s_sctx->c == c ? s_sctx : NULL);
}

static void handle_var(const struct mgos_http_part *part) {
  char buf[12];
  const size_t len = MIN(part->data.len, sizeof(buf) - 1);
  memcpy(buf, part->data.p, len);
  buf[len] = '\0';
  /* Values are short, assume they are not split between packets. */
  if (mg_vcmp(&part->var_name, "commit_timeout") == 0) {
    s_req.opts.commit_timeout = atoi(buf);
  } else if (mg_vcmp(&part->var_name, "ignore_same_version") == 0) {
    s_req.opts.ignore_same_version = (atoi(buf) != 0);
  }
}

static void start_update(struct mg_connection *c) {
  if (mgos_ota_is_in_progress() || s_sctx != NULL) {
    send_result(c, 409, "Another update is in progress.");
    return;
  }
  struct mgos_ota_src_ctx *sctx =
      (struct mgos_ota_src_ctx *) calloc(1, sizeof(*sctx));
  if (sctx == NULL) {
    send_result(c, 500, "Out of memory");
    return;
  }
  sctx->c = c;
  mbuf_init(&sctx->data, 0);
  sctx->size = (int) mgos_http_get_multipart_size(c);
  if (!mgos_ota_start(&s_http_src_if, sctx, &s_req.opts)) {
    free(sctx);
    send_result(c, 500, "Update failed to start");
    return;
  }
  s_sctx = sctx;
}

static void abort_update(struct mg_connection *c) {
  struct mgos_ota_src_ctx *sctx = get_sctx(c);
  if (sctx == NULL) return;
  sctx->c = NULL;
  mgos_ota_abort(-1, "Connection closed");
}

static void handle_part_begin(struct mg_connection *c,
                              const struct mgos_http_part *part) {
  if (!mgos_sys_config_get_update_enable_post()) {
    send_result(c, 400, "POST updates are disabled.");
    return;
  }
  if (part->file_name.len == 0) return;
  /* Any file will do, irrespective of the name of the field. */
  if (get_sctx(c) == NULL) start_update(c);
}

static void handle_part_data(struct mg_connection *c,
                             const struct mgos_http_part *part) {
  struct mgos_ota_src_ctx *sctx = get_sctx(c);
  if (part->file_name.len == 0) {
    handle_var(part);
    return;
  }
  if (sctx == NULL) return;
  if (mbuf_append(&sctx->data, part->data.p, part->data.len) !=
      part->data.len) {
    mgos_ota_abort(-1, "Out of memory");
    return;
  }
  mgos_ota_process();
  sctx = get_sctx(c); /* It may be gone by now. */
  if (sctx != NULL && sctx->data.len >= MAX_BUFFERED) c->is_full = 1;
}

static void update_handler(struct mg_connection *c, int ev, void *ev_data,
                           void *user_data) {
  const struct mgos_http_part *part = (const struct mgos_http_part *) ev_data;
  (void) user_data;
  if (ev == MG_EV_HTTP_MSG) {
    send_result(c, 400, "Update must be sent as multipart/form-data.");
    return;
  }
  const bool ours = (s_req.conn_id == c->id);
  if ((ev == MGOS_HTTP_EV_PART_END || ev == MGOS_HTTP_EV_MULTIPART_END) &&
      !part->ok) {
    abort_update(c);
    if (ours) s_req.msg = NULL;
    return;
  }
  if (ev == MGOS_HTTP_EV_PART_BEGIN && !ours && s_sctx == NULL) {
    memset(&s_req, 0, sizeof(s_req));
    s_req.conn_id = c->id;
    s_req.opts.commit_timeout = mgos_sys_config_get_update_commit_timeout();
  }
  if (send_pending_result(c)) return;
  s_req.in_handler = true;
  switch (ev) {
    case MGOS_HTTP_EV_PART_BEGIN:
      handle_part_begin(c, part);
      break;
    case MGOS_HTTP_EV_PART_DATA:
      handle_part_data(c, part);
      break;
    case MGOS_HTTP_EV_PART_END: {
      struct mgos_ota_src_ctx *sctx = get_sctx(c);
      if (sctx == NULL || part->file_name.len == 0) break;
      sctx->end_of_data = true;
      mgos_ota_process();
      break;
    }
    case MGOS_HTTP_EV_MULTIPART_END:
      if (get_sctx(c) != NULL) {
        /* Firmware is never that small. */
        mgos_ota_abort(-1, "Unexpected end of data");
      } else {
        send_result(c, 400, "No file in the request.");
      }
      break;
  }
  s_req.in_handler = false;
}

static void commit_handler(struct mg_connection *c, int ev, void *ev_data,
                           void *user_data) {
  if (ev != MG_EV_HTTP_MSG) return;
  bool ok = mgos_ota_commit();
  send_result(c, (ok ? 200 : 400), (ok ? "Ok" : "Error"));
  (void) ev_data;
  (void) user_data;
}

static void revert_handler(struct mg_connection *c, int ev, void *ev_data,
                           void *user_data) {
  if (ev != MG_EV_HTTP_MSG) return;
  bool ok = mgos_ota_revert(false /* reboot */);
  send_result(c, (ok ? 200 : 400), (ok ? "Ok" : "Error"));
  if (ok) mgos_system_restart_after(100);
  (void) ev_data;
  (void) user_data;
}

bool mgos_ota_http_server_init(void) {
  const struct mgos_http_endpoint_opts opts = {
      .auth_domain = mgos_sys_config_get_http_auth_domain(),
      .auth_file = mgos_sys_config_get_http_auth_file(),
      .auth_algo = (enum mg_auth_algo) mgos_sys_config_get_http_auth_algo(),
      .multipart = true,
  };
  mgos_register_http_endpoint("/update/commit", commit_handler, NULL);
  mgos_register_http_endpoint("/update/revert", revert_handler, NULL);
  mgos_register_http_endpoint_opt("/update", update_handler, opts);
  return true;
}
