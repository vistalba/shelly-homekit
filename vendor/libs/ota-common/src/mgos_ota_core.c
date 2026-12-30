/*
 * Copyright (c) 2014-2018 Cesanta Software Limited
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

/*
 * OTA core: pulls the update package (an uncompressed ZIP file) from a source,
 * verifies it and passes the files on to the backends.
 */

#include "mgos_ota_core.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "mbedtls/sha1.h"
#include "mbedtls/sha256.h"

#include "common/cs_crc32.h"
#include "common/cs_dbg.h"
#include "common/cs_file.h"
#include "common/cs_time.h"
#include "common/str_util.h"

#include "frozen.h"

#include "mgos_event.h"
#include "mgos_file_utils.h"
#include "mgos_hal.h"
#include "mgos_ro_vars.h"
#include "mgos_sys_config.h"
#include "mgos_utils.h"
#include "mgos_timers.h"
#include "mgos_vfs.h"

#ifndef MGOS_OTA_MAX_BACKENDS
#define MGOS_OTA_MAX_BACKENDS 2
#endif

#ifndef MGOS_OTA_MAX_MANIFEST_SIZE
#define MGOS_OTA_MAX_MANIFEST_SIZE 8192
#endif

#define UPDATE_STATE_FILE "updater.dat"
#define MANIFEST_FILE_NAME "manifest.json"
#define PROGRESS_REPORT_BYTES 50000
#define PROGRESS_REPORT_SECONDS 5
#define WAIT_RETRY_MS 100
#define REBOOT_DELAY_MS 500

#define SHA1_LEN 20
#define SHA256_LEN 32

/* ZIP local file header, all the numbers are little-endian. */
#define ZIP_FILE_HDR_MAGIC 0x04034b50
#define ZIP_CDIR_HDR_MAGIC 0x02014b50
#define ZIP_MAGIC_SIZE 4
#define ZIP_FILE_HDR_SIZE 30
#define ZIP_FLAGS_OFFSET 6
#define ZIP_FLAG_ENCRYPTED (1 << 0)
#define ZIP_FLAG_DESCRIPTOR (1 << 3)
#define ZIP_METHOD_OFFSET 8
#define ZIP_CRC32_OFFSET 14
#define ZIP_COMPRESSED_SIZE_OFFSET 18
#define ZIP_UNCOMPRESSED_SIZE_OFFSET 22
#define ZIP_NAME_LEN_OFFSET 26
#define ZIP_EXTRAS_LEN_OFFSET 28

extern const char *build_id;
extern const char *build_version;

enum ota_state {
  OTA_ST_MANIFEST_HEADER = 0,
  OTA_ST_MANIFEST,
  OTA_ST_BACKENDS_BEGIN,
  OTA_ST_USER_BEGIN,
  OTA_ST_FILE_HEADER,
  OTA_ST_FILE_BEGIN,
  OTA_ST_FILE_DATA,
  OTA_ST_FILE_END,
  OTA_ST_SKIP,
  OTA_ST_FINALIZE,
  OTA_ST_FINISHED,
};

struct ota_backend {
  const struct mgos_ota_backend_if *be_if;
  struct mgos_ota_be_ctx *be_ctx;
  bool active;
  bool finalized;
};

struct ota_ctx {
  const struct mgos_ota_src_if *src_if;
  struct mgos_ota_src_ctx *src_ctx;
  struct mgos_ota_opts opts;

  enum ota_state state;
  enum mgos_ota_state ota_state;
  int result;
  const char *status_msg;

  /* Data read from the source but not processed yet. Alignment is important:
   * backends write directly from this buffer. */
  uint32_t buf[MGOS_UPD_BE_DATA_CHUNK_SIZE / 4];
  size_t buf_len;

  char *manifest;
  struct mgos_ota_manifest_info mi;

  struct mgos_ota_file_info fi;
  uint32_t file_crc32; /* As specified by the ZIP header. */
  uint32_t to_skip;    /* Before the next header. */
  int file_be;         /* Backend that claimed the file. */
  mbedtls_sha1_context sha1;
  mbedtls_sha256_context sha256;

  struct ota_backend be[MGOS_OTA_MAX_BACKENDS];

  mgos_timer_id wdt;
  mgos_timer_id wait_timer;
  uint32_t bytes_read;
  uint32_t last_reported_bytes;
  double last_report_time;
  bool need_reboot;
  bool in_process;
};

static struct ota_ctx *s_ctx = NULL;
static const struct mgos_ota_backend_if *s_backends[MGOS_OTA_MAX_BACKENDS];

extern void mgos_ota_backend_init(void);

static void mgos_ota_finish(struct ota_ctx *ctx, int result, const char *msg);

void bin2hex(const uint8_t *src, int src_len, char *dst) {
  static const char digits[] = "0123456789abcdef";
  for (int i = 0; i < src_len; i++) {
    *dst++ = digits[src[i] >> 4];
    *dst++ = digits[src[i] & 0xf];
  }
  *dst = '\0';
}

static uint16_t get_le16(const void *p) {
  const uint8_t *b = (const uint8_t *) p;
  return (b[0] | (b[1] << 8));
}

static uint32_t get_le32(const void *p) {
  return get_le16(p) | (((uint32_t) get_le16((const uint8_t *) p + 2)) << 16);
}

static struct mg_str tok2str(const struct json_token *t) {
  return mg_mk_str_n(t->ptr, t->len);
}

static void trigger_status_event(void) {
  struct mgos_ota_status s;
  mgos_ota_get_status(&s);
  mgos_event_trigger(MGOS_EVENT_OTA_STATUS, &s);
}

static void set_state(struct ota_ctx *ctx, enum ota_state st) {
  LOG(LL_DEBUG, ("Update state %d -> %d", (int) ctx->state, (int) st));
  ctx->state = st;
}

static void wdt_cb(void *arg) {
  struct ota_ctx *ctx = (struct ota_ctx *) arg;
  ctx->wdt = MGOS_INVALID_TIMER_ID;
  mgos_ota_finish(ctx, -1, "Update timed out");
}

static void feed_wdt(struct ota_ctx *ctx) {
  mgos_clear_timer(ctx->wdt);
  ctx->wdt = mgos_set_timer(ctx->opts.timeout * 1000, 0, wdt_cb, ctx);
}

static void wait_cb(void *arg) {
  struct ota_ctx *ctx = (struct ota_ctx *) arg;
  ctx->wait_timer = MGOS_INVALID_TIMER_ID;
  mgos_ota_process();
}

static int do_wait(struct ota_ctx *ctx) {
  if (ctx->wait_timer == MGOS_INVALID_TIMER_ID) {
    ctx->wait_timer = mgos_set_timer(WAIT_RETRY_MS, 0, wait_cb, ctx);
  }
  return 0;
}

static int fail(struct ota_ctx *ctx, const char *msg) {
  ctx->status_msg = msg;
  return -1;
}

static int backend_fail(struct ota_ctx *ctx, int be) {
  const struct ota_backend *b = &ctx->be[be];
  const char *msg = b->be_if->get_status_msg(b->be_ctx);
  LOG(LL_ERROR, ("Aborted by backend %d: %s", be, (msg ? msg : "")));
  return fail(ctx, (msg != NULL ? msg : "Update failed"));
}

/*
 * Make sure there are at least `len` bytes in the buffer.
 * Returns 1 if there are, 0 if there will be later, < 0 in case of an error.
 */
static int fill_buf(struct ota_ctx *ctx, size_t len) {
  if (ctx->src_if == NULL) return -1; /* Aborted */
  while (ctx->buf_len < len) {
    int n = ctx->src_if->read(ctx->src_ctx, ((char *) ctx->buf) + ctx->buf_len,
                              len - ctx->buf_len);
    if (n == 0) return 0;
    if (n == MGOS_UPD_SRC_END_OF_DATA) {
      return fail(ctx, "Unexpected end of data");
    }
    if (n < 0) return fail(ctx, "Failed to read data");
    ctx->buf_len += n;
    ctx->bytes_read += n;
  }
  return 1;
}

static void report_progress(struct ota_ctx *ctx) {
  const double now = mg_time();
  if (ctx->last_reported_bytes != 0 &&
      ctx->bytes_read - ctx->last_reported_bytes < PROGRESS_REPORT_BYTES &&
      now - ctx->last_report_time < PROGRESS_REPORT_SECONDS) {
    return;
  }
  int size = ctx->src_if->size(ctx->src_ctx);
  if (size > 0) {
    LOG(LL_INFO,
        ("%.2f%% total, %s %d of %d", (double) ctx->bytes_read * 100.0 / size,
         ctx->fi.name, (int) ctx->fi.processed, (int) ctx->fi.size));
  } else {
    LOG(LL_INFO, ("%s %d of %d", ctx->fi.name, (int) ctx->fi.processed,
                  (int) ctx->fi.size));
  }
  if (ctx->bytes_read != ctx->last_reported_bytes) feed_wdt(ctx);
  ctx->last_reported_bytes = ctx->bytes_read;
  ctx->last_report_time = now;
  trigger_status_event();
}

/* Parse the file header, all of it must fit in the buffer. */
static int parse_file_header(struct ota_ctx *ctx) {
  int ret = fill_buf(ctx, ZIP_FILE_HDR_SIZE);
  if (ret <= 0) return ret;
  const char *h = (const char *) ctx->buf;
  if (get_le32(h) != ZIP_FILE_HDR_MAGIC) {
    return fail(ctx, "Malformed archive (invalid header)");
  }
  const size_t name_len = get_le16(h + ZIP_NAME_LEN_OFFSET);
  const size_t extras_len = get_le16(h + ZIP_EXTRAS_LEN_OFFSET);
  if (name_len > sizeof(ctx->buf) - ZIP_FILE_HDR_SIZE) {
    return fail(ctx, "ZIP header too long");
  }
  if ((ret = fill_buf(ctx, ZIP_FILE_HDR_SIZE + name_len)) <= 0) return ret;
  const uint16_t flags = get_le16(h + ZIP_FLAGS_OFFSET);
  const uint32_t csize = get_le32(h + ZIP_COMPRESSED_SIZE_OFFSET);
  const uint32_t size = get_le32(h + ZIP_UNCOMPRESSED_SIZE_OFFSET);
  if (get_le16(h + ZIP_METHOD_OFFSET) != 0 || csize != size ||
      (flags & ZIP_FLAG_ENCRYPTED)) {
    return fail(ctx, "Compressed ZIP files are not supported");
  }
  if (flags & ZIP_FLAG_DESCRIPTOR) {
    return fail(ctx, "Archived file size is unknown");
  }
  /* Use only the file name, without the directory. */
  const char *name = h + ZIP_FILE_HDR_SIZE, *name_end = name + name_len;
  for (const char *p = name; p < name_end; p++) {
    if (*p == '/') name = p + 1;
  }
  if ((size_t)(name_end - name) >= sizeof(ctx->fi.name)) {
    return fail(ctx, "File name too long");
  }
  memset(&ctx->fi, 0, sizeof(ctx->fi));
  memcpy(ctx->fi.name, name, name_end - name);
  ctx->fi.size = size;
  ctx->file_crc32 = get_le32(h + ZIP_CRC32_OFFSET);
  ctx->to_skip = extras_len;
  ctx->buf_len = 0;
  LOG(LL_DEBUG, ("%s: %lu bytes", ctx->fi.name, (unsigned long) size));
  return 1;
}

static int skip_data(struct ota_ctx *ctx) {
  while (ctx->to_skip > 0) {
    size_t len = MIN(ctx->to_skip, sizeof(ctx->buf));
    int ret = fill_buf(ctx, len);
    if (ret <= 0) return ret;
    ctx->to_skip -= len;
    ctx->buf_len = 0;
    report_progress(ctx);
  }
  return 1;
}

static int read_manifest(struct ota_ctx *ctx) {
  int ret = skip_data(ctx);
  if (ret <= 0) return ret;
  const uint32_t size = ctx->fi.size;
  if (size == 0 || size > MGOS_OTA_MAX_MANIFEST_SIZE) {
    return fail(ctx, "Invalid manifest");
  }
  if (ctx->manifest == NULL) {
    ctx->manifest = (char *) calloc(1, size + 1);
    if (ctx->manifest == NULL) return fail(ctx, "Out of memory");
  }
  while (ctx->fi.processed < size) {
    int n = ctx->src_if->read(ctx->src_ctx, ctx->manifest + ctx->fi.processed,
                              size - ctx->fi.processed);
    if (n == 0) return 0;
    if (n < 0) return fail(ctx, "Unexpected end of data");
    ctx->fi.processed += n;
    ctx->bytes_read += n;
  }
  if (cs_crc32(0, (const uint8_t *) ctx->manifest, size) != ctx->file_crc32) {
    return fail(ctx, "Invalid CRC");
  }
  struct json_token name = JSON_INVALID_TOKEN, platform = JSON_INVALID_TOKEN,
                    version = JSON_INVALID_TOKEN, bid = JSON_INVALID_TOKEN,
                    parts = JSON_INVALID_TOKEN;
  if (json_scanf(
          ctx->manifest, size,
          "{name: %T, platform: %T, version: %T, build_id: %T, parts: %T}",
          &name, &platform, &version, &bid, &parts) <= 0) {
    return fail(ctx, "Failed to parse manifest");
  }
  struct mgos_ota_manifest_info *mi = &ctx->mi;
  mi->manifest = mg_mk_str_n(ctx->manifest, size);
  mi->name = tok2str(&name);
  mi->platform = tok2str(&platform);
  mi->version = tok2str(&version);
  mi->build_id = tok2str(&bid);
  mi->parts = tok2str(&parts);
  if (mi->platform.len == 0 || mi->version.len == 0 || mi->build_id.len == 0 ||
      mi->parts.len == 0) {
    return fail(ctx, "Required manifest field missing");
  }
  LOG(LL_INFO, ("FW: %.*s %.*s %s %s -> %.*s %.*s", (int) mi->name.len,
                mi->name.p, (int) mi->platform.len, mi->platform.p,
                build_version, build_id, (int) mi->version.len, mi->version.p,
                (int) mi->build_id.len, mi->build_id.p));
  if (ctx->opts.ignore_same_version &&
      mg_vcmp(&mi->version, build_version) == 0 &&
      mg_vcmp(&mi->build_id, build_id) == 0) {
    ctx->status_msg = "Version is the same as current";
    ctx->result = 1;
    set_state(ctx, OTA_ST_FINISHED);
  }
  return 1;
}

static int backends_begin(struct ota_ctx *ctx) {
  bool have_active = false;
  for (int i = 0; i < MGOS_OTA_MAX_BACKENDS; i++) {
    struct ota_backend *b = &ctx->be[i];
    if (b->be_if == NULL || b->active) continue;
    switch (b->be_if->begin(b->be_ctx, &ctx->mi)) {
      case MGOS_UPD_WAIT:
        LOG(LL_DEBUG, ("Waiting for backend %d", i));
        return do_wait(ctx);
      case MGOS_UPD_OK:
        b->active = have_active = true;
        break;
      case MGOS_UPD_SKIP:
        break;
      case MGOS_UPD_ABORT:
        return backend_fail(ctx, i);
    }
  }
  if (!have_active) {
    return fail(ctx, "Nothing interesting in the update (wrong platform?)");
  }
  return 1;
}

static int user_begin(struct ota_ctx *ctx) {
  struct mgos_ota_begin_arg arg = {.mi = ctx->mi, .result = MGOS_UPD_OK};
  mgos_event_trigger(MGOS_EVENT_OTA_BEGIN, &arg);
  /* The handler may have aborted the update. */
  if (ctx->state == OTA_ST_FINISHED) return ctx->result;
  switch (arg.result) {
    case MGOS_UPD_WAIT:
      return do_wait(ctx);
    case MGOS_UPD_OK:
      return 1;
    default:
      return fail(ctx, "Aborted by event handler");
  }
}

/* Find the part that corresponds to the current file. */
static void find_part(struct ota_ctx *ctx) {
  void *h = NULL;
  struct json_token key, val;
  const struct mg_str name = mg_mk_str(ctx->fi.name);
  while ((h = json_next_key(ctx->mi.parts.p, ctx->mi.parts.len, h, "", &key,
                            &val)) != NULL) {
    struct json_token src = JSON_INVALID_TOKEN;
    json_scanf(val.ptr, val.len, "{src: %T}", &src);
    if (src.len > 0 && mg_strcmp(tok2str(&src), name) == 0) {
      ctx->fi.part = tok2str(&val);
      return;
    }
  }
}

static int file_begin(struct ota_ctx *ctx) {
  ctx->file_be = -1;
  find_part(ctx);
  if (ctx->fi.part.len > 0) {
    unsigned long size = ctx->fi.size;
    json_scanf(ctx->fi.part.p, ctx->fi.part.len, "{size: %lu}", &size);
    if (size != ctx->fi.size) return fail(ctx, "File size mismatch");
  }
  for (int i = 0; i < MGOS_OTA_MAX_BACKENDS; i++) {
    struct ota_backend *b = &ctx->be[i];
    if (!b->active) continue;
    switch (b->be_if->file_begin(b->be_ctx, &ctx->fi)) {
      case MGOS_UPD_WAIT:
        return do_wait(ctx);
      case MGOS_UPD_OK:
        LOG(LL_DEBUG, ("%s claimed by backend %d", ctx->fi.name, i));
        ctx->file_be = i;
        mbedtls_sha1_free(&ctx->sha1);
        mbedtls_sha1_init(&ctx->sha1);
        mbedtls_sha256_free(&ctx->sha256);
        mbedtls_sha256_init(&ctx->sha256);
        if (mbedtls_sha1_starts(&ctx->sha1) != 0 ||
            mbedtls_sha256_starts(&ctx->sha256, 0 /* is224 */) != 0) {
          return fail(ctx, "Failed to compute checksum");
        }
        return 1;
      case MGOS_UPD_SKIP:
        break;
      case MGOS_UPD_ABORT:
        return backend_fail(ctx, i);
    }
  }
  LOG(LL_DEBUG, ("%s not claimed, skipping", ctx->fi.name));
  return 1;
}

static int update_checksums(struct ota_ctx *ctx, size_t len) {
  const uint8_t *data = (const uint8_t *) ctx->buf;
  ctx->fi.crc32 = cs_crc32(ctx->fi.crc32, data, len);
  if (mbedtls_sha1_update(&ctx->sha1, data, len) != 0 ||
      mbedtls_sha256_update(&ctx->sha256, data, len) != 0) {
    return fail(ctx, "Failed to compute checksum");
  }
  return 1;
}

static int file_data(struct ota_ctx *ctx) {
  struct ota_backend *b = &ctx->be[ctx->file_be];
  while (ctx->fi.size - ctx->fi.processed >= sizeof(ctx->buf)) {
    int ret = fill_buf(ctx, sizeof(ctx->buf));
    if (ret <= 0) return ret;
    if (update_checksums(ctx, sizeof(ctx->buf)) < 0) return -1;
    ret = b->be_if->file_data(
        b->be_ctx, &ctx->fi,
        mg_mk_str_n((const char *) ctx->buf, sizeof(ctx->buf)));
    if (ret < 0) return backend_fail(ctx, ctx->file_be);
    if (ret != (int) sizeof(ctx->buf)) {
      return fail(ctx, "Not all data was processed");
    }
    ctx->fi.processed += sizeof(ctx->buf);
    ctx->buf_len = 0;
    report_progress(ctx);
  }
  return 1;
}

static int verify_checksum(struct ota_ctx *ctx, const char *name,
                           struct json_token exp, const uint8_t *digest,
                           size_t len) {
  char hex[SHA256_LEN * 2 + 1];
  if (exp.len == 0) return 0; /* Not specified */
  if (exp.len != (int) len * 2) {
    return fail(ctx, "Invalid file checksum format");
  }
  bin2hex(digest, len, hex);
  if (strncasecmp(exp.ptr, hex, exp.len) != 0) {
    LOG(LL_ERROR, ("%s: %s mismatch, want %.*s, got %s", ctx->fi.name, name,
                   exp.len, exp.ptr, hex));
    return fail(ctx, "Invalid checksum");
  }
  return 1;
}

static int file_end(struct ota_ctx *ctx) {
  const size_t tail_len = ctx->fi.size - ctx->fi.processed;
  int ret = fill_buf(ctx, tail_len);
  if (ret <= 0) return ret;
  if (update_checksums(ctx, tail_len) < 0) return -1;
  if (ctx->fi.crc32 != ctx->file_crc32) {
    LOG(LL_ERROR,
        ("%s: Invalid CRC, want 0x%lx, got 0x%lx", ctx->fi.name,
         (unsigned long) ctx->file_crc32, (unsigned long) ctx->fi.crc32));
    return fail(ctx, "Invalid CRC");
  }
  struct json_token sha1 = JSON_INVALID_TOKEN, sha256 = JSON_INVALID_TOKEN;
  json_scanf(ctx->fi.part.p, ctx->fi.part.len, "{cs_sha1: %T, cs_sha256: %T}",
             &sha1, &sha256);
  uint8_t digest[SHA256_LEN];
  if (mbedtls_sha1_finish(&ctx->sha1, digest) != 0 ||
      verify_checksum(ctx, "SHA1", sha1, digest, SHA1_LEN) < 0) {
    return fail(ctx, "Invalid checksum");
  }
  if (mbedtls_sha256_finish(&ctx->sha256, digest) != 0 ||
      verify_checksum(ctx, "SHA256", sha256, digest, SHA256_LEN) < 0) {
    return fail(ctx, "Invalid checksum");
  }
  struct ota_backend *b = &ctx->be[ctx->file_be];
  ret = b->be_if->file_end(b->be_ctx, &ctx->fi,
                           mg_mk_str_n((const char *) ctx->buf, tail_len));
  if (ret < 0) return backend_fail(ctx, ctx->file_be);
  if (ret != (int) tail_len) return fail(ctx, "Not all data was processed");
  LOG(LL_DEBUG, ("%s: OK", ctx->fi.name));
  ctx->fi.processed = ctx->fi.size;
  ctx->buf_len = 0;
  report_progress(ctx);
  return 1;
}

static int finalize(struct ota_ctx *ctx) {
  /* Always store the state: file system will be carried over and there may be
   * a stale one. */
  if (!mgos_ota_set_commit_timeout(ctx->opts.commit_timeout)) {
    return fail(ctx, "Cannot save update status");
  }
  for (int i = 0; i < MGOS_OTA_MAX_BACKENDS; i++) {
    struct ota_backend *b = &ctx->be[i];
    if (!b->active || b->finalized) continue;
    bool need_reboot = false;
    switch (b->be_if->finalize(b->be_ctx, &need_reboot)) {
      case MGOS_UPD_WAIT:
        return do_wait(ctx);
      case MGOS_UPD_OK:
      case MGOS_UPD_SKIP:
        b->finalized = true;
        ctx->need_reboot |= need_reboot;
        break;
      case MGOS_UPD_ABORT:
        return backend_fail(ctx, i);
    }
  }
  ctx->status_msg =
      (ctx->need_reboot ? "Update applied, rebooting"
                        : "Update applied, no reboot required");
  return 1;
}

/*
 * Returns 0 if there is nothing more to do at the moment,
 * otherwise the final result: 1 for success, < 0 for error.
 */
static int process(struct ota_ctx *ctx) {
  while (true) {
    int ret = 1;
    switch (ctx->state) {
      case OTA_ST_MANIFEST_HEADER:
        if ((ret = parse_file_header(ctx)) <= 0) return ret;
        if (strcmp(ctx->fi.name, MANIFEST_FILE_NAME) != 0) {
          LOG(LL_ERROR, ("Got %s instead of %s", ctx->fi.name,
                         MANIFEST_FILE_NAME));
          return fail(ctx, "Expected manifest, found something else");
        }
        set_state(ctx, OTA_ST_MANIFEST);
        break;
      case OTA_ST_MANIFEST:
        if ((ret = read_manifest(ctx)) <= 0) return ret;
        if (ctx->state == OTA_ST_FINISHED) break;
        set_state(ctx, OTA_ST_BACKENDS_BEGIN);
        break;
      case OTA_ST_BACKENDS_BEGIN:
        if ((ret = backends_begin(ctx)) <= 0) return ret;
        set_state(ctx, OTA_ST_USER_BEGIN);
        break;
      case OTA_ST_USER_BEGIN:
        if ((ret = user_begin(ctx)) <= 0) return ret;
        ctx->ota_state = MGOS_OTA_STATE_PROGRESS;
        trigger_status_event();
        set_state(ctx, OTA_ST_FILE_HEADER);
        break;
      case OTA_ST_FILE_HEADER:
        if ((ret = fill_buf(ctx, ZIP_MAGIC_SIZE)) <= 0) return ret;
        if (get_le32(ctx->buf) == ZIP_CDIR_HDR_MAGIC) {
          LOG(LL_DEBUG, ("Reached the end of archive"));
          set_state(ctx, OTA_ST_FINALIZE);
          break;
        }
        if ((ret = parse_file_header(ctx)) <= 0) return ret;
        set_state(ctx, OTA_ST_FILE_BEGIN);
        break;
      case OTA_ST_FILE_BEGIN:
        if ((ret = skip_data(ctx)) <= 0) return ret;
        if ((ret = file_begin(ctx)) <= 0) return ret;
        if (ctx->file_be < 0) {
          ctx->to_skip = ctx->fi.size;
          set_state(ctx, OTA_ST_SKIP);
        } else {
          set_state(ctx, OTA_ST_FILE_DATA);
        }
        break;
      case OTA_ST_FILE_DATA:
        if ((ret = file_data(ctx)) <= 0) return ret;
        set_state(ctx, OTA_ST_FILE_END);
        break;
      case OTA_ST_FILE_END:
        if ((ret = file_end(ctx)) <= 0) return ret;
        set_state(ctx, OTA_ST_FILE_HEADER);
        break;
      case OTA_ST_SKIP:
        if ((ret = skip_data(ctx)) <= 0) return ret;
        set_state(ctx, OTA_ST_FILE_HEADER);
        break;
      case OTA_ST_FINALIZE:
        return finalize(ctx);
      case OTA_ST_FINISHED:
        return ctx->result;
    }
  }
}

/* Runs when nothing refers to the context anymore. */
static void free_ctx(struct ota_ctx *ctx) {
  mgos_clear_timer(ctx->wdt);
  mgos_clear_timer(ctx->wait_timer);
  for (int i = 0; i < MGOS_OTA_MAX_BACKENDS; i++) {
    struct ota_backend *b = &ctx->be[i];
    if (b->be_if != NULL && b->be_if->free_ctx != NULL) {
      b->be_if->free_ctx(b->be_ctx);
    }
  }
  mbedtls_sha1_free(&ctx->sha1);
  mbedtls_sha256_free(&ctx->sha256);
  free(ctx->manifest);
  if (s_ctx == ctx) s_ctx = NULL;
  free(ctx);
}

static void mgos_ota_finish(struct ota_ctx *ctx, int result, const char *msg) {
  const bool success = (result > 0);
  if (msg != NULL) ctx->status_msg = msg;
  if (ctx->status_msg == NULL) ctx->status_msg = "Update failed";
  ctx->result = result;
  ctx->state = OTA_ST_FINISHED;
  ctx->ota_state = (success ? MGOS_OTA_STATE_SUCCESS : MGOS_OTA_STATE_ERROR);
  LOG((success ? LL_INFO : LL_ERROR),
      ("Update finished, result %d (%s)", result, ctx->status_msg));
  if (ctx->src_if != NULL) {
    const struct mgos_ota_src_if *src_if = ctx->src_if;
    ctx->src_if = NULL;
    src_if->close(ctx->src_ctx, result, ctx->status_msg);
  }
  trigger_status_event();
  if (success && ctx->need_reboot) {
    LOG(LL_INFO, ("Update requires reboot"));
    mgos_system_restart_after(REBOOT_DELAY_MS);
  }
  /* If invoked from within process(), it will be freed there. */
  if (!ctx->in_process) free_ctx(ctx);
}

void mgos_ota_process(void) {
  struct ota_ctx *ctx = s_ctx;
  if (ctx == NULL || ctx->in_process) return;
  ctx->in_process = true;
  int ret = process(ctx);
  /* src_if is reset if update has been aborted in the meantime. */
  if (ret != 0 && ctx->src_if != NULL) mgos_ota_finish(ctx, ret, NULL);
  ctx->in_process = false;
  if (ctx->src_if == NULL) free_ctx(ctx);
}

bool mgos_ota_start(const struct mgos_ota_src_if *src_if,
                    struct mgos_ota_src_ctx *src_ctx,
                    const struct mgos_ota_opts *opts) {
  struct mgos_ota_boot_state bs;
  if (s_ctx != NULL) {
    LOG(LL_ERROR, ("Update already in progress"));
    return false;
  }
  if (!mgos_ota_boot_get_state(&bs)) {
    LOG(LL_ERROR, ("OTA is not supported"));
    return false;
  }
  if (!bs.is_committed) {
    LOG(LL_ERROR, ("Previous update has not been committed yet"));
    return false;
  }
  /*
   * Signatures are not supported. If the device was set up to require them,
   * it must not accept an update without checking.
   */
  if (mgos_sys_config_get_update_sig_req_mask() > 0) {
    LOG(LL_ERROR, ("Signature verification failed"));
    return false;
  }
  struct ota_ctx *ctx = (struct ota_ctx *) calloc(1, sizeof(*ctx));
  if (ctx == NULL) {
    LOG(LL_ERROR, ("Out of memory"));
    return false;
  }
  ctx->src_if = src_if;
  ctx->src_ctx = src_ctx;
  if (opts != NULL) ctx->opts = *opts;
  if (ctx->opts.timeout <= 0) {
    ctx->opts.timeout = mgos_sys_config_get_update_timeout();
  }
  if (ctx->opts.commit_timeout < 0) ctx->opts.commit_timeout = 0;
  mbedtls_sha1_init(&ctx->sha1);
  mbedtls_sha256_init(&ctx->sha256);
  ctx->wait_timer = MGOS_INVALID_TIMER_ID;
  ctx->wdt = MGOS_INVALID_TIMER_ID;
  feed_wdt(ctx);
  for (int i = 0; i < MGOS_OTA_MAX_BACKENDS; i++) {
    if (s_backends[i] == NULL) continue;
    ctx->be[i].be_if = s_backends[i];
    ctx->be[i].be_ctx = s_backends[i]->create_ctx();
  }
  s_ctx = ctx;
  LOG(LL_INFO, ("Starting, timeout %d, commit timeout %d, mem %d",
                ctx->opts.timeout, ctx->opts.commit_timeout,
                (int) mgos_get_free_heap_size()));
  return true;
}

bool mgos_ota_abort(int result, const char *msg) {
  struct ota_ctx *ctx = s_ctx;
  if (ctx == NULL || ctx->src_if == NULL) return false;
  mgos_ota_finish(ctx, (result < 0 ? result : -1),
                  (msg != NULL ? msg : "Aborted by user"));
  return true;
}

bool mgos_ota_is_in_progress(void) {
  return (s_ctx != NULL);
}

void mgos_ota_register_backend(const struct mgos_ota_backend_if *be_if) {
  for (int i = 0; i < MGOS_OTA_MAX_BACKENDS; i++) {
    if (s_backends[i] != NULL) continue;
    s_backends[i] = be_if;
    return;
  }
  LOG(LL_ERROR, ("Too many backends"));
}

int mgos_ota_src_read_mbuf(struct mbuf *mb, void *buf, int len) {
  int n = MIN(len, (int) mb->len);
  if (n <= 0) return 0;
  memcpy(buf, mb->buf, n);
  mbuf_remove(mb, n);
  return n;
}

const char *mgos_ota_state_str(enum mgos_ota_state state) {
  switch (state) {
    case MGOS_OTA_STATE_IDLE:
      return "idle";
    case MGOS_OTA_STATE_PROGRESS:
      return "progress";
    case MGOS_OTA_STATE_ERROR:
      return "error";
    case MGOS_OTA_STATE_SUCCESS:
      return "success";
  }
  return "";
}

bool mgos_ota_get_status(struct mgos_ota_status *s) {
  struct mgos_ota_boot_state bs;
  memset(s, 0, sizeof(*s));
  const struct ota_ctx *ctx = s_ctx;
  if (ctx != NULL) {
    s->state = ctx->ota_state;
    s->msg = ctx->status_msg;
    int size = (ctx->src_if ? ctx->src_if->size(ctx->src_ctx) : 0);
    if (size > 0) {
      s->progress_percent = (int) (ctx->bytes_read * 100.0 / size);
    }
  }
  if (s->msg == NULL) s->msg = mgos_ota_state_str(s->state);
  if (!mgos_ota_boot_get_state(&bs)) return false;
  s->is_committed = bs.is_committed;
  s->partition = bs.active_slot;
  s->commit_timeout = (bs.is_committed ? 0 : mgos_ota_get_commit_timeout());
  return true;
}

bool mgos_ota_is_committed(void) {
  struct mgos_ota_boot_state bs;
  if (!mgos_ota_boot_get_state(&bs)) return false;
  return bs.is_committed;
}

bool mgos_ota_commit(void) {
  if (mgos_ota_is_committed()) return false;
  mgos_ota_boot_commit();
  remove(UPDATE_STATE_FILE);
  trigger_status_event();
  return true;
}

bool mgos_ota_revert(bool reboot) {
  if (mgos_ota_is_committed()) return false;
  mgos_ota_boot_revert();
  if (reboot) mgos_system_restart();
  return true;
}

/* The file is a single int: it is read by the new firmware, whatever it is. */
int mgos_ota_get_commit_timeout(void) {
  size_t len = 0;
  int32_t res = 0;
  char *data = cs_read_file(UPDATE_STATE_FILE, &len);
  if (data == NULL) return 0;
  if (len >= sizeof(res)) memcpy(&res, data, sizeof(res));
  free(data);
  return res;
}

bool mgos_ota_set_commit_timeout(int commit_timeout) {
  int32_t val = commit_timeout;
  FILE *fp = fopen(UPDATE_STATE_FILE, "w");
  if (fp == NULL) return false;
  bool ret = (fwrite(&val, sizeof(val), 1, fp) == 1);
  if (fclose(fp) != 0) ret = false;
  return ret;
}

static void commit_timer_cb(void *arg) {
  if (!mgos_ota_is_committed()) {
    LOG(LL_ERROR, ("Update commit timeout expired"));
    mgos_ota_revert(true /* reboot */);
  }
  (void) arg;
}

void mgos_ota_boot_finish(bool is_successful, bool is_first) {
  /*
   * If boot is not successful, there's only one thing to do:
   * revert update (if any) and reboot.
   * If this was the first boot after an update, this will revert it.
   */
  LOG(LL_DEBUG, ("%d %d", is_successful, is_first));
  if (!is_first) return;
  if (!is_successful) {
    mgos_ota_revert(true /* reboot */);
    /* Not reached */
    return;
  }
  /* We booted. Now see if we have any special instructions. */
  int commit_timeout = mgos_ota_get_commit_timeout();
  if (commit_timeout > 0) {
    LOG(LL_INFO, ("Arming commit watchdog for %d seconds", commit_timeout));
    mgos_set_timer(commit_timeout * 1000, 0 /* repeat */, commit_timer_cb,
                   NULL);
  } else {
    mgos_ota_commit();
  }
  trigger_status_event();
}

bool mgos_ota_merge_fs_should_copy_file(const char *old_fs_path,
                                        const char *new_fs_path,
                                        const char *file_name)
    __attribute__((weak));
bool mgos_ota_merge_fs_should_copy_file(const char *old_fs_path,
                                        const char *new_fs_path,
                                        const char *file_name) {
  struct stat st;
  char path[MG_MAX_PATH];
  snprintf(path, sizeof(path), "%s/%s", new_fs_path, file_name);
  (void) old_fs_path;
  return (stat(path, &st) != 0);
}

bool mgos_ota_merge_fs(const char *old_fs_path, const char *new_fs_path) {
  bool ret = false;
  DIR *dir = opendir(old_fs_path);
  if (dir == NULL) {
    LOG(LL_ERROR, ("Failed to open root directory"));
    return false;
  }
  struct dirent *de;
  while ((de = readdir(dir)) != NULL) {
    char from[MG_MAX_PATH], to[MG_MAX_PATH];
    mgos_wdt_feed();
    if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
    if (!mgos_ota_merge_fs_should_copy_file(old_fs_path, new_fs_path,
                                            de->d_name)) {
      continue;
    }
    if (snprintf(from, sizeof(from), "%s/%s", old_fs_path, de->d_name) >=
            (int) sizeof(from) ||
        snprintf(to, sizeof(to), "%s/%s", new_fs_path, de->d_name) >=
            (int) sizeof(to)) {
      goto out;
    }
    LOG(LL_INFO, ("Copying %s", from));
    if (!mgos_file_copy(from, to)) {
      LOG(LL_ERROR, ("Failed to copy %s", from));
      goto out;
    }
  }
  ret = true;

out:
  closedir(dir);
  return ret;
}

bool mgos_ota_update_fs(const char *old_fs_path, const char *new_fs_path)
    __attribute__((weak));
bool mgos_ota_update_fs(const char *old_fs_path, const char *new_fs_path) {
  return mgos_ota_merge_fs(old_fs_path, new_fs_path);
}

bool mgos_ota_common_init(void) {
  mgos_ota_backend_init();
  return true;
}
