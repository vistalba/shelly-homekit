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

#include "esp32xx_updater.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_flash_encrypt.h"
#include "esp_idf_version.h"
#include "esp_image_format.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "nvs.h"

#include "mbedtls/md.h"

#include "common/cs_dbg.h"
#include "common/mg_str.h"
#include "common/platform.h"
#include "common/str_util.h"

#include "frozen.h"

#include "mgos_hal.h"
#include "mgos_ota_backend.h"
#include "mgos_ota_core.h"
#include "mgos_utils.h"
#include "mgos_vfs.h"
#include "mgos_vfs_internal.h"

#include "esp32xx_fs.h"

/*
 * Since boot loader does not provide a way to store flags, we use NVS.
 * We store a 32-bit uint with old slot, new slot and first boot flag.
 * This is also how the stock firmware does it, format must not be changed.
 */
#define UPDATE_NVS_NAMESPACE "mgos"
#define UPDATE_NVS_KEY_FLAGS "update"
#define UPDATE_MERGE_FS 0x200
#define UPDATE_FIRST_BOOT 0x100
#define UPDATE_NVS_VAL(old_slot, new_slot, first_boot, merge_fs) \
  (((merge_fs) ? UPDATE_MERGE_FS : 0) |                          \
   ((first_boot) ? UPDATE_FIRST_BOOT : 0) |                      \
   (((new_slot) & 0xf) << 4) | ((old_slot) & 0xf))
#define UPDATE_OLD_SLOT(v) ((v) & 0x0f)
#define UPDATE_NEW_SLOT(v) (((v) >> 4) & 0x0f)
/* In this key we store type and opts of the old FS. */
#define UPDATE_NVS_KEY_OLD_FS "update_old_fs"

#define SHA1_HEX_LEN 40
#define SHA256_LEN 32
#define SHA256_HEX_LEN (SHA256_LEN * 2)

#define FLASH_SECTOR_SIZE 0x1000
#define FLASH_BLOCK_SIZE 0x10000

/* Location of the flash params in the header of the boot loader image. */
#define FLASH_PARAMS_OFFSET 2
#define FLASH_PARAMS_LEN 2

/* Slot numbers are in 4-bit fields. */
#define MAX_OTA_SLOTS 16

struct part_info {
  struct json_token src;
  /* SHA1 or SHA256, depending on the length. Newer stock firmware only comes
   * with the latter. */
  struct json_token cs;
};

struct mgos_ota_be_ctx {
  const char *status_msg;

  struct part_info boot, app, fs;
  bool update_bootloader;
  esp_partition_t boot_partition;
  uint8_t dev_flash_params[FLASH_PARAMS_LEN]; /* What the device has. */
  uint8_t img_flash_params[FLASH_PARAMS_LEN]; /* What the image has. */

  const esp_partition_t *cur_app_partition;
  const esp_partition_t *app_partition;
  const esp_partition_t *fs_partition;

  const struct part_info *wpart;
  const esp_partition_t *write_partition;
  size_t write_offset;
  size_t erased_till;
};

static uint32_t s_boot_status = 0;

/* If set, restart is performed by means of a full system reset. */
extern bool g_system_restart_sys_reset;

extern void bin2hex(const uint8_t *src, int src_len, char *dst);

static struct mgos_ota_be_ctx *esp32xx_ota_create_ctx(void) {
  return (struct mgos_ota_be_ctx *) calloc(1, sizeof(struct mgos_ota_be_ctx));
}

static const char *esp32xx_ota_get_status_msg(struct mgos_ota_be_ctx *ctx) {
  return (ctx != NULL ? ctx->status_msg : "Out of memory");
}

static enum mgos_ota_result ota_abort(struct mgos_ota_be_ctx *ctx,
                                      const char *msg) {
  ctx->status_msg = msg;
  return MGOS_UPD_ABORT;
}

/* Returns the slot or < 0 in case of an error. */
static int find_inactive_slot(const esp_partition_t **cur_app_partition,
                              const esp_partition_t **new_app_partition,
                              const esp_partition_t **new_fs_partition,
                              const char **status_msg) {
  *cur_app_partition = esp_ota_get_boot_partition();
  if (*cur_app_partition == NULL ||
      (*cur_app_partition)->subtype < ESP_PARTITION_SUBTYPE_APP_OTA_MIN) {
    *status_msg = "Not in OTA boot mode";
    return -1;
  }
  const int cur_slot = SUBTYPE_TO_SLOT((*cur_app_partition)->subtype);
  for (int i = 1; i < MAX_OTA_SLOTS; i++) {
    const int slot = (cur_slot + i) % MAX_OTA_SLOTS;
    *new_app_partition = esp_partition_find_first(
        ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_OTA(slot), NULL);
    if (*new_app_partition == NULL) continue;
    *new_fs_partition = esp32xx_find_fs_for_app_slot(slot);
    if (*new_fs_partition == NULL) {
      *status_msg = "No fs slots";
      return -3;
    }
    return slot;
  }
  *status_msg = "No app slots";
  return -2;
}

static void get_part_info(const struct mgos_ota_manifest_info *mi,
                          const char *fmt, struct part_info *pi) {
  struct json_token part = JSON_INVALID_TOKEN, sha256 = JSON_INVALID_TOKEN;
  json_scanf(mi->parts.p, mi->parts.len, fmt, &part);
  if (part.len <= 0) return;
  json_scanf(part.ptr, part.len, "{src: %T, cs_sha1: %T, cs_sha256: %T}",
             &pi->src, &pi->cs, &sha256);
  if (pi->cs.len == 0) pi->cs = sha256;
}

static bool is_valid_cs(const struct json_token *cs) {
  return (cs->len == SHA1_HEX_LEN || cs->len == SHA256_HEX_LEN);
}

static enum mgos_ota_result esp32xx_ota_begin(
    struct mgos_ota_be_ctx *ctx, const struct mgos_ota_manifest_info *mi) {
  if (ctx == NULL) return MGOS_UPD_ABORT;
  if (mg_vcmp(&mi->platform, CS_STRINGIFY_MACRO(FW_ARCHITECTURE)) != 0) {
    return MGOS_UPD_SKIP;
  }

  if (find_inactive_slot(&ctx->cur_app_partition, &ctx->app_partition,
                         &ctx->fs_partition, &ctx->status_msg) < 0) {
    return MGOS_UPD_ABORT;
  }

  unsigned int boot_addr = 0;
  int update_bootloader = false;
  json_scanf(mi->parts.p, mi->parts.len, "{boot: {addr: %u, update: %B}}",
             &boot_addr, &update_bootloader);
  get_part_info(mi, "{boot: %T}", &ctx->boot);
  get_part_info(mi, "{app: %T}", &ctx->app);
  get_part_info(mi, "{fs: %T}", &ctx->fs);

  if (ctx->app.src.len == 0 || ctx->app.cs.len == 0 || ctx->fs.src.len == 0 ||
      ctx->fs.cs.len == 0 ||
      (update_bootloader &&
       (ctx->boot.src.len == 0 || ctx->boot.cs.len == 0))) {
    return ota_abort(ctx, "Incomplete update package");
  }
  if (!is_valid_cs(&ctx->app.cs) || !is_valid_cs(&ctx->fs.cs) ||
      (update_bootloader && !is_valid_cs(&ctx->boot.cs))) {
    return ota_abort(ctx, "Invalid checksum format");
  }

  ctx->update_bootloader = update_bootloader;
  if (update_bootloader) {
    if (boot_addr != CONFIG_BOOTLOADER_OFFSET_IN_FLASH) {
      return ota_abort(ctx, "Invalid boot write addr");
    }
    /* Create a bootloader "partition", so esp_partition_* API can be used. */
    esp_partition_t *bp = &ctx->boot_partition;
    *bp = *ctx->cur_app_partition; /* Flash chip and other bits. */
    bp->address = boot_addr;
    bp->size = CONFIG_PARTITION_TABLE_OFFSET - boot_addr;
    /* If encryption is enabled, boot loader must be encrypted. */
    bp->encrypted = esp_flash_encryption_enabled();
    strcpy(bp->label, "boot");
    if (esp_partition_read(bp, FLASH_PARAMS_OFFSET, ctx->dev_flash_params,
                           FLASH_PARAMS_LEN) != ESP_OK) {
      return ota_abort(ctx, "Failed to read flash params");
    }
    LOG(LL_INFO, ("Boot: %.*s -> 0x%x enc %d, current flash params: 0x%02x%02x",
                  (int) ctx->boot.src.len, ctx->boot.src.ptr, boot_addr,
                  bp->encrypted, ctx->dev_flash_params[0],
                  ctx->dev_flash_params[1]));
  }

  LOG(LL_INFO,
      ("App: %.*s -> %s enc %d, FS: %.*s -> %s enc %d", (int) ctx->app.src.len,
       ctx->app.src.ptr, ctx->app_partition->label,
       ctx->app_partition->encrypted, (int) ctx->fs.src.len, ctx->fs.src.ptr,
       ctx->fs_partition->label, ctx->fs_partition->encrypted));

  return MGOS_UPD_OK;
}

/*
 * If `flash_params` is not NULL, it's what flash params are replaced with when
 * computing the checksum.
 */
static bool compute_checksum(const esp_partition_t *p, size_t len,
                             const uint8_t *flash_params, bool sha256,
                             char *cs_hex) {
  bool ret = false;
  uint8_t digest[SHA256_LEN];
  mbedtls_md_context_t md_ctx;
  const mbedtls_md_info_t *md =
      mbedtls_md_info_from_type(sha256 ? MBEDTLS_MD_SHA256 : MBEDTLS_MD_SHA1);
  mbedtls_md_init(&md_ctx);
  if (len > p->size || mbedtls_md_setup(&md_ctx, md, 0 /* hmac */) != 0 ||
      mbedtls_md_starts(&md_ctx) != 0) {
    goto cleanup;
  }
  for (size_t offset = 0; offset < len;) {
    uint8_t tmp[MGOS_UPD_BE_DATA_CHUNK_SIZE];
    const size_t n = MIN(len - offset, sizeof(tmp));
    esp_err_t err = esp_partition_read(p, offset, tmp, n);
    if (err != ESP_OK) {
      LOG(LL_ERROR, ("Error reading %s at offset %u: %d", p->label,
                     (unsigned int) offset, err));
      goto cleanup;
    }
    if (offset == 0 && flash_params != NULL) {
      memcpy(tmp + FLASH_PARAMS_OFFSET, flash_params, FLASH_PARAMS_LEN);
    }
    if (mbedtls_md_update(&md_ctx, tmp, n) != 0) goto cleanup;
    offset += n;
    mgos_wdt_feed();
  }
  if (mbedtls_md_finish(&md_ctx, digest) != 0) goto cleanup;
  bin2hex(digest, mbedtls_md_get_size(md), cs_hex);
  ret = true;

cleanup:
  mbedtls_md_free(&md_ctx);
  return ret;
}

static bool verify_checksum(const esp_partition_t *p, size_t len,
                            const uint8_t *flash_params,
                            const struct json_token *exp, bool critical) {
  char cs_hex[SHA256_HEX_LEN + 1];
  const bool sha256 = (exp->len == SHA256_HEX_LEN);
  if (!compute_checksum(p, len, flash_params, sha256, cs_hex)) return false;
  bool ret = (strncasecmp(cs_hex, exp->ptr, exp->len) == 0);
  LOG((ret || !critical ? LL_DEBUG : LL_ERROR),
      ("%s: %u @ 0x%x, %s %s, expected %.*s", p->label, (unsigned int) len,
       (unsigned int) p->address, (sha256 ? "SHA256" : "SHA1"), cs_hex,
       (int) exp->len, exp->ptr));
  return ret;
}

static bool is_part_file(const struct mgos_ota_file_info *fi,
                         const struct part_info *pi) {
  const struct mg_str src = mg_mk_str_n(pi->src.ptr, pi->src.len);
  return (src.len > 0 && mg_vcmp(&src, fi->name) == 0);
}

static enum mgos_ota_result esp32xx_ota_file_begin(
    struct mgos_ota_be_ctx *ctx, const struct mgos_ota_file_info *fi) {
  if (is_part_file(fi, &ctx->app)) {
    ctx->wpart = &ctx->app;
    ctx->write_partition = ctx->app_partition;
  } else if (is_part_file(fi, &ctx->fs)) {
    ctx->wpart = &ctx->fs;
    ctx->write_partition = ctx->fs_partition;
  } else if (ctx->update_bootloader && is_part_file(fi, &ctx->boot)) {
    ctx->wpart = &ctx->boot;
    ctx->write_partition = &ctx->boot_partition;
  } else {
    LOG(LL_DEBUG, ("Not interesting: %s", fi->name));
    return MGOS_UPD_SKIP;
  }
  ctx->write_offset = ctx->erased_till = 0;
  if (fi->size > ctx->write_partition->size) {
    return ota_abort(ctx, "File is too big");
  }
  if (ctx->wpart != &ctx->boot &&
      verify_checksum(ctx->write_partition, fi->size, NULL,
                      &ctx->wpart->cs, false /* critical */)) {
    LOG(LL_INFO, ("Skip writing %s (digest matches)", fi->name));
    return MGOS_UPD_SKIP;
  }
  LOG(LL_INFO, ("Writing %s @ 0x%x", fi->name,
                (unsigned int) ctx->write_partition->address));
  return MGOS_UPD_OK;
}

static esp_err_t erase_till(struct mgos_ota_be_ctx *ctx, size_t end) {
  const esp_partition_t *p = ctx->write_partition;
  while (ctx->erased_till < end) {
    size_t len = FLASH_SECTOR_SIZE;
    /* Erasing a block is a lot faster than sector by sector. */
    if ((p->address + ctx->erased_till) % FLASH_BLOCK_SIZE == 0 &&
        ctx->erased_till + FLASH_BLOCK_SIZE <= p->size) {
      len = FLASH_BLOCK_SIZE;
    }
    esp_err_t err = esp_partition_erase_range(p, ctx->erased_till, len);
    LOG((err == ESP_OK ? LL_DEBUG : LL_ERROR),
        ("Erase %d @ %d = %d", (int) len, (int) ctx->erased_till, err));
    if (err != ESP_OK) return err;
    ctx->erased_till += len;
    mgos_wdt_feed();
  }
  return ESP_OK;
}

static int write_data(struct mgos_ota_be_ctx *ctx, void *data, size_t len) {
  if (erase_till(ctx, ctx->write_offset + len) != ESP_OK) {
    ctx->status_msg = "Failed to erase";
    return -1;
  }
  uint8_t *params = NULL;
  if (ctx->wpart == &ctx->boot && ctx->write_offset == 0) {
    params = ((uint8_t *) data) + FLASH_PARAMS_OFFSET;
    memcpy(ctx->img_flash_params, params, FLASH_PARAMS_LEN);
    memcpy(params, ctx->dev_flash_params, FLASH_PARAMS_LEN);
  }
  esp_err_t err =
      esp_partition_write(ctx->write_partition, ctx->write_offset, data, len);
  if (params != NULL) memcpy(params, ctx->img_flash_params, FLASH_PARAMS_LEN);
  if (err != ESP_OK) {
    LOG(LL_ERROR,
        ("Write %d @ %d failed: %d", (int) len, (int) ctx->write_offset, err));
    ctx->status_msg = "Failed to write data";
    return -1;
  }
  ctx->write_offset += len;
  return (int) len;
}

static int esp32xx_ota_file_data(struct mgos_ota_be_ctx *ctx,
                                 const struct mgos_ota_file_info *fi,
                                 struct mg_str data) {
  (void) fi;
  return write_data(ctx, (void *) data.p, data.len);
}

static int esp32xx_ota_file_end(struct mgos_ota_be_ctx *ctx,
                                const struct mgos_ota_file_info *fi,
                                struct mg_str tail) {
  const esp_partition_t *p = ctx->write_partition;
  if (tail.len > 0) {
    /* With encryption, writes must be multiples of 16 bytes. */
    uint32_t tmp[MGOS_UPD_BE_DATA_CHUNK_SIZE / 4];
    memset(tmp, 0xff, sizeof(tmp));
    memcpy(tmp, tail.p, tail.len);
    if (write_data(ctx, tmp, (tail.len + 15) & ~15) < 0) return -1;
  }
  const uint8_t *params =
      (ctx->wpart == &ctx->boot ? ctx->img_flash_params : NULL);
  if (!verify_checksum(p, fi->size, params, &ctx->wpart->cs,
                       true /* critical */)) {
    ctx->status_msg = "Digest mismatch";
    return -10;
  }
  if (ctx->wpart == &ctx->app) {
    esp_image_metadata_t md;
    const esp_partition_pos_t pos = {.offset = p->address, .size = p->size};
    memset(&md, 0, sizeof(md));
    if (esp_image_verify(ESP_IMAGE_VERIFY, &pos, &md) != ESP_OK) {
      ctx->status_msg = "Invalid app image";
      return -11;
    }
  }
  LOG(LL_INFO, ("%s verified (%.*s)", p->label, (int) ctx->wpart->cs.len,
                ctx->wpart->cs.ptr));
  return (int) tail.len;
}

static bool set_update_status(int old_slot, int new_slot, bool first_boot,
                              bool merge_fs) {
  bool ret = false;
  nvs_handle_t h;
  esp_err_t err = nvs_open(UPDATE_NVS_NAMESPACE, NVS_READWRITE, &h);
  if (err != ESP_OK) {
    LOG(LL_ERROR, ("Failed to open NVS: %d", err));
    return false;
  }
  const uint32_t val = UPDATE_NVS_VAL(old_slot, new_slot, first_boot, merge_fs);
  if (first_boot && merge_fs) {
    char *old_fs_val = NULL;
    mg_asprintf(&old_fs_val, 0, "%s %s", mgos_vfs_get_root_fs_type(),
                mgos_vfs_get_root_fs_opts());
    if (old_fs_val == NULL) goto cleanup;
    err = nvs_set_str(h, UPDATE_NVS_KEY_OLD_FS, old_fs_val);
    free(old_fs_val);
  }
  if (err == ESP_OK) err = nvs_set_u32(h, UPDATE_NVS_KEY_FLAGS, val);
  if (err == ESP_OK) err = nvs_commit(h);
  if (err != ESP_OK) {
    LOG(LL_ERROR, ("Failed to set: %d", err));
    goto cleanup;
  }
  LOG(LL_DEBUG, ("New status: %08x", (unsigned int) val));
  s_boot_status = val;
  ret = true;

cleanup:
  nvs_close(h);
  return ret;
}

static uint32_t get_update_status(void) {
  uint32_t val = 0;
  nvs_handle_t h;
  esp_err_t err = nvs_open(UPDATE_NVS_NAMESPACE, NVS_READONLY, &h);
  if (err != ESP_OK) {
    /* This is normal, meaning no update has taken place yet. */
    if (err != ESP_ERR_NVS_NOT_FOUND) {
      LOG(LL_ERROR, ("Failed to open NVS: %d", err));
    }
    return 0;
  }
  err = nvs_get_u32(h, UPDATE_NVS_KEY_FLAGS, &val);
  if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
    LOG(LL_ERROR, ("Failed to get: %d", err));
  } else {
    LOG(LL_DEBUG, ("Update status: %08x", (unsigned int) val));
  }
  nvs_close(h);
  return val;
}

static bool esp32xx_set_boot_slot(int slot) {
  const esp_partition_t *p = esp_partition_find_first(
      ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_OTA(slot), NULL);
  if (p == NULL) return false;
  LOG(LL_INFO, ("Setting boot partition to %s", p->label));
  return (esp_ota_set_boot_partition(p) == ESP_OK);
}

/* Version is "4.2", "v4.4.1" or similar. Returns 402, 404; 0 if unknown. */
static int parse_idf_version(const char *s) {
  if (*s == 'v') s++;
  char *end = NULL;
  const int major = strtol(s, &end, 10);
  if (end == s || *end != '.') return 0;
  return major * 100 + strtol(end + 1, NULL, 10);
}

static enum mgos_ota_result esp32xx_ota_finalize(struct mgos_ota_be_ctx *ctx,
                                                 bool *need_reboot) {
  const int cur_slot = SUBTYPE_TO_SLOT(ctx->cur_app_partition->subtype);
  const int new_slot = SUBTYPE_TO_SLOT(ctx->app_partition->subtype);
  if (!set_update_status(cur_slot, new_slot, true /* first_boot */,
                         true /* merge_fs */)) {
    return ota_abort(ctx, "Failed to set update status");
  }
  if (!esp32xx_set_boot_slot(new_slot)) {
    set_update_status(cur_slot, cur_slot, false, false);
    return ota_abort(ctx, "Failed to set boot partition");
  }
  /*
   * WiFi of the older versions fails to initialize after a soft reset if the
   * version we use now was running before. Stock firmware is affected.
   */
  esp_app_desc_t desc = {};
  if (esp_ota_get_partition_description(ctx->app_partition, &desc) == ESP_OK) {
    desc.idf_ver[sizeof(desc.idf_ver) - 1] = '\0';
    if (parse_idf_version(desc.idf_ver) < 404) {
      LOG(LL_INFO, ("Will perform sysreset (workaround)"));
      g_system_restart_sys_reset = true;
    }
  }
  *need_reboot = true;
  return MGOS_UPD_OK;
}

static void esp32xx_ota_free_ctx(struct mgos_ota_be_ctx *ctx) {
  free(ctx);
}

static bool copy_partition(const esp_partition_t *src,
                           const esp_partition_t *dst) {
  esp_err_t err;
  char cs_hex[SHA256_HEX_LEN + 1];
  const struct json_token cs = {.ptr = cs_hex, .len = SHA1_HEX_LEN};
  if (src->size > dst->size) return false;
  if (!compute_checksum(src, src->size, NULL, false /* sha256 */, cs_hex)) {
    return false;
  }
  if (verify_checksum(dst, src->size, NULL, &cs, false /* critical */)) {
    LOG(LL_INFO,
        ("%s -> %s: digest matched (%s)", src->label, dst->label, cs_hex));
    return true;
  }
  for (size_t offset = 0; offset < src->size;) {
    uint32_t buf[128];
    const size_t n = MIN(src->size - offset, sizeof(buf));
    if (offset % FLASH_SECTOR_SIZE == 0 &&
        (err = esp_partition_erase_range(dst, offset, FLASH_SECTOR_SIZE)) !=
            ESP_OK) {
      LOG(LL_ERROR,
          ("%s: erase @ %u failed: %d", dst->label, (unsigned) offset, err));
      return false;
    }
    if ((err = esp_partition_read(src, offset, buf, n)) != ESP_OK) {
      LOG(LL_ERROR,
          ("%s: read @ %u failed: %d", src->label, (unsigned) offset, err));
      return false;
    }
    if ((err = esp_partition_write(dst, offset, buf, n)) != ESP_OK) {
      LOG(LL_ERROR,
          ("%s: write @ %u failed: %d", dst->label, (unsigned) offset, err));
      return false;
    }
    offset += n;
    mgos_wdt_feed();
  }
  return verify_checksum(dst, src->size, NULL, cs_hex, true /* critical */);
}

int mgos_ota_create_snapshot(void) {
  const esp_partition_t *cur_app, *new_app, *new_fs;
  const char *status_msg = NULL;
  int slot = find_inactive_slot(&cur_app, &new_app, &new_fs, &status_msg);
  if (slot < 0) {
    LOG(LL_ERROR, ("%s", status_msg));
    return slot;
  }
  const esp_partition_t *cur_fs =
      esp32xx_find_fs_for_app_slot(SUBTYPE_TO_SLOT(cur_app->subtype));
  if (cur_fs == NULL) return -1;
  LOG(LL_INFO, ("Snapshot: %s -> %s, %s -> %s", cur_app->label, new_app->label,
                cur_fs->label, new_fs->label));
  if (!copy_partition(cur_app, new_app)) return -2;
  if (!copy_partition(cur_fs, new_fs)) return -3;
  LOG(LL_INFO, ("Snapshot created"));
  return slot;
}

bool mgos_ota_boot_get_state(struct mgos_ota_boot_state *bs) {
  memset(bs, 0, sizeof(*bs));
  bs->active_slot = UPDATE_NEW_SLOT(s_boot_status);
  bs->revert_slot = UPDATE_OLD_SLOT(s_boot_status);
  bs->is_committed = !(s_boot_status & UPDATE_FIRST_BOOT);
  return true;
}

bool mgos_ota_boot_set_state(const struct mgos_ota_boot_state *bs) {
  return (set_update_status(bs->revert_slot, bs->active_slot,
                            !bs->is_committed /* first_boot */,
                            false /* merge_fs */) &&
          esp32xx_set_boot_slot(bs->active_slot));
}

void mgos_ota_boot_revert(void) {
  int slot = UPDATE_OLD_SLOT(s_boot_status);
  if (slot == UPDATE_NEW_SLOT(s_boot_status)) return;
  LOG(LL_ERROR, ("Reverting to slot %d", slot));
  set_update_status(slot, slot, false /* first_boot */, false /* merge_fs */);
  esp32xx_set_boot_slot(slot);
}

void mgos_ota_boot_commit(void) {
  int slot = UPDATE_NEW_SLOT(s_boot_status);
  if (set_update_status(UPDATE_OLD_SLOT(s_boot_status), slot,
                        false /* first_boot */, false /* merge_fs */) &&
      esp32xx_set_boot_slot(slot)) {
    LOG(LL_INFO, ("Committed slot %d", slot));
  } else {
    LOG(LL_ERROR, ("Failed to commit update"));
  }
}

int mgos_ota_apply_update(void) {
  int ret = -1;
  nvs_handle_t h = 0;
  char *old_fs_val = NULL;
  const int old_slot = UPDATE_OLD_SLOT(s_boot_status);
  if (UPDATE_NEW_SLOT(s_boot_status) == old_slot ||
      !(s_boot_status & UPDATE_MERGE_FS)) {
    return 0;
  }
  const esp_partition_t *old_fs_part = esp32xx_find_fs_for_app_slot(old_slot);
  if (old_fs_part == NULL) {
    LOG(LL_ERROR, ("No old FS partition"));
    return -1;
  }

  const char *old_fs_type = mgos_vfs_get_root_fs_type();
  const char *old_fs_opts = mgos_vfs_get_root_fs_opts();

  if (nvs_open(UPDATE_NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
    size_t l = 0;
    if (nvs_get_str(h, UPDATE_NVS_KEY_OLD_FS, NULL, &l) == ESP_OK &&
        (old_fs_val = (char *) malloc(l)) != NULL &&
        nvs_get_str(h, UPDATE_NVS_KEY_OLD_FS, old_fs_val, &l) == ESP_OK) {
      char *sp = strchr(old_fs_val, ' ');
      if (sp != NULL) {
        *sp = '\0';
        old_fs_type = old_fs_val;
        old_fs_opts = sp + 1;
      }
    }
    nvs_close(h);
  }

  if (!esp32xx_fs_mount_part(old_fs_part->label, "/old", old_fs_type,
                             old_fs_opts)) {
    LOG(LL_ERROR, ("Failed to mount old file system"));
    goto out;
  }

  ret = (mgos_ota_update_fs("/old", "/") ? 0 : -2);

  mgos_vfs_umount("/old");

out:
  free(old_fs_val);
  return ret;
}

void esp32xx_updater_early_init(void) {
  s_boot_status = get_update_status();
  if (!mgos_ota_is_first_boot()) return;
  /*
   * Tombstone the current config. If anything goes wrong between now and
   * commit, next boot will use the old slot.
   */
  const uint32_t bs = s_boot_status;
  const int old_slot = UPDATE_OLD_SLOT(bs);
  set_update_status(old_slot, old_slot, false /* first_boot */,
                    false /* merge_fs */);
  s_boot_status = bs;
  esp32xx_set_boot_slot(old_slot);
}

bool mgos_ota_is_first_boot(void) {
  return (s_boot_status & UPDATE_FIRST_BOOT) != 0;
}

static const struct mgos_ota_backend_if s_esp32xx_ota_if = {
    .create_ctx = esp32xx_ota_create_ctx,
    .get_status_msg = esp32xx_ota_get_status_msg,
    .begin = esp32xx_ota_begin,
    .file_begin = esp32xx_ota_file_begin,
    .file_data = esp32xx_ota_file_data,
    .file_end = esp32xx_ota_file_end,
    .finalize = esp32xx_ota_finalize,
    .free_ctx = esp32xx_ota_free_ctx,
};

void mgos_ota_backend_init(void) {
  mgos_ota_register_backend(&s_esp32xx_ota_if);
}
