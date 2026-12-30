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

#include "mgos_ota_backend.h"
#include "mgos_ota_core.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <c_types.h>
#include <spi_flash.h>

#include "mbedtls/sha1.h"

#include "common/cs_dbg.h"
#include "common/str_util.h"

#include "frozen.h"

#include "mgos_hal.h"
#include "mgos_utils.h"
#include "mgos_vfs.h"
#include "mgos_vfs_dev.h"

#include "esp_flash_writer.h"
#include "esp_fs.h"
#include "esp_missing_includes.h"
#include "esp_rboot.h"
#include "esp_vfs_dev_sysflash.h"

#define CS_LEN 20 /* SHA1 */
#define CS_HEX_LEN (CS_LEN * 2)
#define CS_HEX_BUF_SIZE (CS_HEX_LEN + 1)

#define BOOT_F_MERGE_FS (1U << 0)

#define FLASH_PARAMS_ADDR 0

/* Boot loader and its config, 0x0000 - 0x7fff. */
#define BOOT_AREA_SIZE 0x8000
/* RF calibration and system params, at the end of the flash. */
#define SYS_PARAMS_AREA_SIZE 0x4000

/*
 * Packages that do not specify addresses for the second slot explicitly
 * are the ones built for the following flash layouts.
 */
#define FW2_OFFSET 0x100000
#define FW2_ADDR_2M 0x108000
#define FS2_END_2M 0x1fb000
#define FW2_ADDR_4M 0x200000
#define FS2_ADDR_4M 0x300000

struct slot_info {
  int id;
  uint32_t fw_addr;
  uint32_t fw_size;
  uint32_t fs_addr;
  uint32_t fs_size;
};

struct part_info {
  struct json_token src;
  struct json_token cs_sha1;
};

struct mgos_ota_be_ctx {
  const char *status_msg;
  struct slot_info cur, next;
  struct part_info boot, fw, fs;
  bool update_bootloader;
  uint32_t rf_cal_data_addr;
  union {
    uint8_t bytes[4];
    uint32_t align4;
  } flash_params;

  struct esp_flash_write_ctx wctx;
  const struct part_info *wpart;
};

extern void bin2hex(const uint8_t *src, int src_len, char *dst);

static void get_slot_info(int id, struct slot_info *si) {
  const rboot_config *cfg = get_rboot_config();
  si->id = id;
  si->fw_addr = cfg->roms[id];
  si->fw_size = cfg->roms_sizes[id];
  si->fs_addr = cfg->fs_addresses[id];
  si->fs_size = cfg->fs_sizes[id];
}

static struct mgos_ota_be_ctx *esp_ota_create_ctx(void) {
  return (struct mgos_ota_be_ctx *) calloc(1, sizeof(struct mgos_ota_be_ctx));
}

static const char *esp_ota_get_status_msg(struct mgos_ota_be_ctx *ctx) {
  return (ctx != NULL ? ctx->status_msg : "Out of memory");
}

static enum mgos_ota_result ota_abort(struct mgos_ota_be_ctx *ctx,
                                      const char *msg) {
  ctx->status_msg = msg;
  return MGOS_UPD_ABORT;
}

static bool intersects(uint32_t addr1, uint32_t size1, uint32_t addr2,
                       uint32_t size2) {
  return (addr1 < addr2 + size2 && addr2 < addr1 + size1);
}

/* Checks that the area can be written without breaking what's running now. */
static bool check_area(const struct mgos_ota_be_ctx *ctx, uint32_t addr,
                       uint32_t size, uint32_t other_addr,
                       uint32_t other_size) {
  const uint32_t flash_size = esp_vfs_dev_sysflash_get_size(NULL);
  const uint32_t sys_params_addr = flash_size - SYS_PARAMS_AREA_SIZE;
  const struct {
    const char *name;
    uint32_t addr, size;
  } areas[] = {
      {"boot", 0, BOOT_AREA_SIZE},
      {"fw", ctx->cur.fw_addr, ctx->cur.fw_size},
      {"fs", ctx->cur.fs_addr, ctx->cur.fs_size},
      {"new", other_addr, other_size},
      {"sys", sys_params_addr, SYS_PARAMS_AREA_SIZE},
  };
  if (addr >= flash_size || size > flash_size - addr) {
    LOG(LL_ERROR, ("%lu @ %#lx: out of bounds", (unsigned long) size,
                   (unsigned long) addr));
    return false;
  }
  for (size_t i = 0; i < ARRAY_SIZE(areas); i++) {
    if (!intersects(addr, size, areas[i].addr, areas[i].size)) continue;
    LOG(LL_ERROR,
        ("%lu @ %#lx: would overwrite %s (%lu @ %#lx)", (unsigned long) size,
         (unsigned long) addr, areas[i].name, (unsigned long) areas[i].size,
         (unsigned long) areas[i].addr));
    return false;
  }
  return true;
}

static enum mgos_ota_result esp_ota_begin(
    struct mgos_ota_be_ctx *ctx, const struct mgos_ota_manifest_info *mi) {
  if (ctx == NULL) return MGOS_UPD_ABORT;
  if (mg_vcmp(&mi->platform, "esp8266") != 0) return MGOS_UPD_SKIP;

  struct json_token boot = JSON_INVALID_TOKEN, fw = JSON_INVALID_TOKEN,
                    fs = JSON_INVALID_TOKEN;
  unsigned int rf_cal_data_addr = 0;
  json_scanf(mi->parts.p, mi->parts.len,
             "{boot: %T, fw: %T, fs: %T, rf_cal_data: {addr: %u}}", &boot, &fw,
             &fs, &rf_cal_data_addr);
  if (fw.len == 0 || fs.len == 0) return ota_abort(ctx, "Invalid manifest");

  int update_bootloader = false;
  if (boot.len > 0) {
    json_scanf(boot.ptr, boot.len, "{src: %T, cs_sha1: %T, update: %B}",
               &ctx->boot.src, &ctx->boot.cs_sha1, &update_bootloader);
  }
  const char *part_fmt = "{src: %T, addr: %u, addr1: %u, size: %u, cs_sha1: %T}";
  unsigned int fw_addr = 0, fw_addr1 = 0, fw_size = 0;
  unsigned int fs_addr = 0, fs_addr1 = 0, fs_size = 0;
  json_scanf(fw.ptr, fw.len, part_fmt, &ctx->fw.src, &fw_addr, &fw_addr1,
             &fw_size, &ctx->fw.cs_sha1);
  json_scanf(fs.ptr, fs.len, part_fmt, &ctx->fs.src, &fs_addr, &fs_addr1,
             &fs_size, &ctx->fs.cs_sha1);

  if (ctx->fw.src.len == 0 || ctx->fw.cs_sha1.len == 0 || fw_addr == 0 ||
      ctx->fs.src.len == 0 || ctx->fs.cs_sha1.len == 0 || fs_addr == 0 ||
      (update_bootloader &&
       (ctx->boot.src.len == 0 || ctx->boot.cs_sha1.len == 0))) {
    return ota_abort(ctx, "Incomplete update package");
  }
  if (ctx->fw.cs_sha1.len != CS_HEX_LEN || ctx->fs.cs_sha1.len != CS_HEX_LEN ||
      (update_bootloader && ctx->boot.cs_sha1.len != CS_HEX_LEN)) {
    return ota_abort(ctx, "Invalid checksum format");
  }

  struct mgos_ota_boot_state bs;
  if (!mgos_ota_boot_get_state(&bs)) {
    return ota_abort(ctx, "Failed to get boot info");
  }
  get_slot_info(bs.active_slot, &ctx->cur);
  get_slot_info((bs.active_slot == 0 ? 1 : 0), &ctx->next);
  if (ctx->next.fw_addr == 0) {
    return ota_abort(ctx, "OTA is not supported in this build");
  }

  /*
   * The package determines where to put things: the layout it was built for may
   * be different from ours. This matters when changing to and from the stock
   * firmware.
   */
  if (ctx->next.id == 0) {
    ctx->next.fw_addr = fw_addr;
    ctx->next.fs_addr = fs_addr;
  } else {
    if (fw_addr1 == 0) fw_addr1 = fw_addr + FW2_OFFSET;
    if (fs_addr1 == 0) {
      if (fw_addr1 == FW2_ADDR_2M) {
        fs_addr1 = FS2_END_2M - fs_size;
      } else if (fw_addr1 == FW2_ADDR_4M) {
        fs_addr1 = FS2_ADDR_4M;
      } else {
        fs_addr1 = ctx->next.fs_addr;
      }
    }
    ctx->next.fw_addr = fw_addr1;
    ctx->next.fs_addr = fs_addr1;
  }
  ctx->next.fw_size = ctx->next.fs_size = 0;
  ctx->rf_cal_data_addr = rf_cal_data_addr;

  ctx->update_bootloader = update_bootloader;
  if (update_bootloader) {
    /*
     * Preserve old flash params.
     * We need bytes 2 and 3, but the first 2 bytes are constant anyway, so we
     * read and write 4 for simplicity.
     */
    if (spi_flash_read(FLASH_PARAMS_ADDR, &ctx->flash_params.align4, 4) != 0) {
      return ota_abort(ctx, "Failed to read flash params");
    }
    LOG(LL_INFO,
        ("Boot: %.*s, current flash params: 0x%02x%02x",
         (int) ctx->boot.src.len, ctx->boot.src.ptr,
         ctx->flash_params.bytes[2], ctx->flash_params.bytes[3]));
  }

  LOG(LL_INFO,
      ("Slot %d, FW: %.*s -> %#lx, FS %.*s -> %#lx", ctx->next.id,
       (int) ctx->fw.src.len, ctx->fw.src.ptr,
       (unsigned long) ctx->next.fw_addr, (int) ctx->fs.src.len,
       ctx->fs.src.ptr, (unsigned long) ctx->next.fs_addr));

  return MGOS_UPD_OK;
}

static bool compute_checksum(uint32_t addr, size_t len, char *cs_hex) {
  bool ret = false;
  uint8_t digest[CS_LEN];
  mbedtls_sha1_context sha1;
  mbedtls_sha1_init(&sha1);
  if (mbedtls_sha1_starts(&sha1) != 0) goto out;
  while (len != 0) {
    uint32_t read_buf[16];
    uint32_t to_read = MIN(len, sizeof(read_buf));
    /* Length of the read must be a multiple of 4. */
    if (spi_flash_read(addr, read_buf, (to_read + 3) & ~3) != 0) {
      LOG(LL_ERROR, ("Failed to read %lu bytes from %#lx",
                     (unsigned long) to_read, (unsigned long) addr));
      goto out;
    }
    if (mbedtls_sha1_update(&sha1, (uint8_t *) read_buf, to_read) != 0) {
      goto out;
    }
    mgos_wdt_feed();
    addr += to_read;
    len -= to_read;
  }
  if (mbedtls_sha1_finish(&sha1, digest) != 0) goto out;
  bin2hex(digest, sizeof(digest), cs_hex);
  ret = true;

out:
  mbedtls_sha1_free(&sha1);
  return ret;
}

static bool verify_checksum(uint32_t addr, size_t len, const char *exp_cs_hex,
                            bool critical) {
  char cs_hex[CS_HEX_BUF_SIZE];
  if (!compute_checksum(addr, len, cs_hex)) return false;
  bool ret = (strncasecmp(cs_hex, exp_cs_hex, CS_HEX_LEN) == 0);
  LOG((ret || !critical ? LL_DEBUG : LL_ERROR),
      ("SHA1 %u @ %#lx = %.*s, want %.*s", (unsigned int) len,
       (unsigned long) addr, CS_HEX_LEN, cs_hex, CS_HEX_LEN, exp_cs_hex));
  return ret;
}

static bool is_part_file(const struct mgos_ota_file_info *fi,
                         const struct part_info *pi) {
  const struct mg_str src = mg_mk_str_n(pi->src.ptr, pi->src.len);
  return (src.len > 0 && mg_vcmp(&src, fi->name) == 0);
}

static enum mgos_ota_result esp_ota_file_begin(
    struct mgos_ota_be_ctx *ctx, const struct mgos_ota_file_info *fi) {
  uint32_t addr;
  struct esp_flash_write_ctx *wctx = &ctx->wctx;
  if (ctx->update_bootloader && is_part_file(fi, &ctx->boot)) {
    if (fi->size > BOOT_CONFIG_ADDR) {
      return ota_abort(ctx, "Boot loader too big");
    }
    addr = 0;
    ctx->wpart = &ctx->boot;
  } else if (is_part_file(fi, &ctx->fw)) {
    addr = ctx->next.fw_addr;
    if (!check_area(ctx, addr, fi->size, ctx->next.fs_addr,
                    ctx->next.fs_size)) {
      return ota_abort(ctx, "Bounds check failed");
    }
    ctx->wpart = &ctx->fw;
    ctx->next.fw_size = fi->size;
  } else if (is_part_file(fi, &ctx->fs)) {
    addr = ctx->next.fs_addr;
    if (!check_area(ctx, addr, fi->size, ctx->next.fw_addr,
                    ctx->next.fw_size)) {
      return ota_abort(ctx, "Bounds check failed");
    }
    ctx->wpart = &ctx->fs;
    ctx->next.fs_size = fi->size;
  } else {
    LOG(LL_DEBUG, ("Not interesting: %s", fi->name));
    return MGOS_UPD_SKIP;
  }
  if (verify_checksum(addr, fi->size, ctx->wpart->cs_sha1.ptr, false)) {
    LOG(LL_INFO, ("Skip writing %s (%lu) @ %#lx (digest matches)", fi->name,
                  (unsigned long) fi->size, (unsigned long) addr));
    return MGOS_UPD_SKIP;
  }
  if (!esp_init_flash_write_ctx(wctx, addr, fi->size)) {
    return ota_abort(ctx, "Failed to start write");
  }
  LOG(LL_INFO, ("Start writing %s (%lu) @ %#lx", fi->name,
                (unsigned long) fi->size, (unsigned long) addr));
  return MGOS_UPD_OK;
}

/* Chunk size is a multiple of 4, so data is always written in full. */
static int esp_ota_file_data(struct mgos_ota_be_ctx *ctx,
                             const struct mgos_ota_file_info *fi,
                             struct mg_str data) {
  int res = esp_flash_write(&ctx->wctx, data);
  if (res != (int) data.len) {
    ctx->status_msg = "Write failed";
    return -1;
  }
  (void) fi;
  return res;
}

static int esp_ota_file_end(struct mgos_ota_be_ctx *ctx,
                            const struct mgos_ota_file_info *fi,
                            struct mg_str tail) {
  const size_t aligned_len = tail.len & ~3;
  const struct mg_str p1 = mg_mk_str_n(tail.p, aligned_len);
  const struct mg_str p2 =
      mg_mk_str_n(tail.p + aligned_len, tail.len - aligned_len);
  if ((p1.len > 0 && esp_flash_write(&ctx->wctx, p1) != (int) p1.len) ||
      (p2.len > 0 && esp_flash_write(&ctx->wctx, p2) != (int) p2.len)) {
    ctx->status_msg = "Write failed";
    return -1;
  }
  if (!verify_checksum(ctx->wctx.addr, fi->size, ctx->wpart->cs_sha1.ptr,
                       true)) {
    ctx->status_msg = "Invalid checksum";
    return -2;
  }
  LOG(LL_INFO, ("Write finished, checksum ok"));
  if (ctx->wpart == &ctx->boot) {
    LOG(LL_INFO, ("Restoring flash params"));
    if (spi_flash_write(FLASH_PARAMS_ADDR, &ctx->flash_params.align4, 4) != 0) {
      ctx->status_msg = "Failed to write flash params";
      return -3;
    }
  }
  memset(&ctx->wctx, 0, sizeof(ctx->wctx));
  return (int) tail.len;
}

/* Force RF calibration at the next boot, the new SDK may need it. */
static bool reset_rf_cal_data(uint32_t addr) {
  const uint32_t blank = 0xffffffff;
  struct esp_flash_write_ctx wctx;
  LOG(LL_INFO, ("Resetting RF cal data @ %#lx", (unsigned long) addr));
  /* The sector is erased first. */
  return (esp_init_flash_write_ctx(&wctx, addr, FLASH_SECTOR_SIZE) &&
          esp_flash_write(&wctx, mg_mk_str_n((const char *) &blank,
                                             sizeof(blank))) == sizeof(blank));
}

static enum mgos_ota_result esp_ota_finalize(struct mgos_ota_be_ctx *ctx,
                                             bool *need_reboot) {
  const struct slot_info *next = &ctx->next;
  if (next->fw_size == 0) return ota_abort(ctx, "Missing fw part");
  if (next->fs_size == 0) return ota_abort(ctx, "Missing fs part");

  if (ctx->rf_cal_data_addr != 0) {
    const uint32_t addr = ctx->rf_cal_data_addr, size = FLASH_SECTOR_SIZE;
    if (addr > esp_vfs_dev_sysflash_get_size(NULL) - size ||
        intersects(addr, size, 0, BOOT_AREA_SIZE) ||
        intersects(addr, size, ctx->cur.fw_addr, ctx->cur.fw_size) ||
        intersects(addr, size, ctx->cur.fs_addr, ctx->cur.fs_size) ||
        intersects(addr, size, next->fw_addr, next->fw_size) ||
        intersects(addr, size, next->fs_addr, next->fs_size)) {
      return ota_abort(ctx, "Bounds check failed");
    }
    if (!reset_rf_cal_data(addr)) {
      return ota_abort(ctx, "Failed to reset RF cal data");
    }
  }

  rboot_config *cfg = get_rboot_config();
  cfg->previous_rom = ctx->cur.id;
  cfg->current_rom = next->id;
  cfg->roms[next->id] = next->fw_addr;
  cfg->roms_sizes[next->id] = next->fw_size;
  cfg->fs_addresses[next->id] = next->fs_addr;
  cfg->fs_sizes[next->id] = next->fs_size;
  cfg->is_first_boot = cfg->fw_updated = true;
  cfg->boot_attempts = 0;
  cfg->user_flags |= BOOT_F_MERGE_FS;
  if (!rboot_set_config(cfg)) {
    return ota_abort(ctx, "Failed to set boot config");
  }
  LOG(LL_INFO,
      ("New rboot config: prev_rom: %d, current_rom: %d, "
       "fw: %lu @ %#lx, fs: %lu @ %#lx",
       (int) cfg->previous_rom, (int) cfg->current_rom,
       (unsigned long) next->fw_size, (unsigned long) next->fw_addr,
       (unsigned long) next->fs_size, (unsigned long) next->fs_addr));
  *need_reboot = true;
  return MGOS_UPD_OK;
}

static void esp_ota_free_ctx(struct mgos_ota_be_ctx *ctx) {
  free(ctx);
}

int mgos_ota_apply_update(void) {
  rboot_config *cfg = get_rboot_config();
  if (!(cfg->user_flags & BOOT_F_MERGE_FS)) return 0;
  const uint32_t old_fs_addr = cfg->fs_addresses[cfg->previous_rom];
  const uint32_t old_fs_size = cfg->fs_sizes[cfg->previous_rom];
  LOG(LL_INFO, ("Mounting old FS: %lu @ %#lx", (unsigned long) old_fs_size,
                (unsigned long) old_fs_addr));
  if (!esp_fs_mount2(old_fs_addr, old_fs_size, "oldroot", NULL, NULL, "/old")) {
    LOG(LL_ERROR, ("Update failed: cannot mount previous file system"));
    return -1;
  }

  int ret = (mgos_ota_update_fs("/old", "/") ? 0 : -2);

  mgos_vfs_umount("/old");
  mgos_vfs_dev_unregister("oldroot");

  if (ret == 0) {
    cfg->user_flags &= ~BOOT_F_MERGE_FS;
    rboot_set_config(cfg);
  }

  return ret;
}

static bool copy_region(uint32_t src_addr, uint32_t dst_addr, size_t len) {
  char cs_hex[CS_HEX_BUF_SIZE];
  if (!compute_checksum(src_addr, len, cs_hex)) return false;
  if (verify_checksum(dst_addr, len, cs_hex, false)) {
    LOG(LL_DEBUG,
        ("Skip copying %u @ %#lx -> %#lx (digest matches)", (unsigned int) len,
         (unsigned long) src_addr, (unsigned long) dst_addr));
    return true;
  }
  LOG(LL_DEBUG, ("Copy %u @ %#lx -> %#lx (%s)", (unsigned int) len,
                 (unsigned long) src_addr, (unsigned long) dst_addr, cs_hex));
  /* Sizes of the parts are not necessarily a multiple of 4. */
  const size_t copy_len = (len + 3) & ~3;
  struct esp_flash_write_ctx wctx;
  if (!esp_init_flash_write_ctx(&wctx, dst_addr, copy_len)) return false;
  for (uint32_t offset = 0; offset < copy_len;) {
    uint32_t read_buf[128];
    const int n = MIN(copy_len - offset, sizeof(read_buf));
    if (spi_flash_read(src_addr + offset, read_buf, n) != 0) {
      LOG(LL_ERROR,
          ("Failed to read %d @ %#lx", n, (unsigned long) src_addr + offset));
      return false;
    }
    if (esp_flash_write(&wctx, mg_mk_str_n((const char *) read_buf, n)) != n) {
      return false;
    }
    offset += n;
    mgos_wdt_feed();
  }
  return verify_checksum(dst_addr, len, cs_hex, true);
}

int mgos_ota_create_snapshot(void) {
  struct slot_info rsi, wsi;
  struct mgos_ota_boot_state bs;
  if (!mgos_ota_boot_get_state(&bs)) return -1;
  get_slot_info(bs.active_slot, &rsi);
  get_slot_info((bs.active_slot == 0 ? 1 : 0), &wsi);
  LOG(LL_INFO,
      ("Snapshot: %d -> %d, FW: %#lx (%lu) -> %#lx, FS: %#lx (%lu) -> %#lx",
       rsi.id, wsi.id, (unsigned long) rsi.fw_addr, (unsigned long) rsi.fw_size,
       (unsigned long) wsi.fw_addr, (unsigned long) rsi.fs_addr,
       (unsigned long) rsi.fs_size, (unsigned long) wsi.fs_addr));
  if (!copy_region(rsi.fw_addr, wsi.fw_addr, rsi.fw_size)) return -2;
  if (!copy_region(rsi.fs_addr, wsi.fs_addr, rsi.fs_size)) return -3;
  rboot_config *cfg = get_rboot_config();
  cfg->roms_sizes[wsi.id] = rsi.fw_size;
  cfg->fs_sizes[wsi.id] = rsi.fs_size;
  if (!rboot_set_config(cfg)) return -4;
  LOG(LL_INFO, ("Snapshot created"));
  return wsi.id;
}

bool mgos_ota_boot_get_state(struct mgos_ota_boot_state *bs) {
  const rboot_config *cfg = get_rboot_config();
  if (cfg == NULL) return false;
  LOG(LL_DEBUG, ("cur %d prev %d fwu %d", cfg->current_rom, cfg->previous_rom,
                 cfg->fw_updated));
  memset(bs, 0, sizeof(*bs));
  bs->active_slot = cfg->current_rom;
  bs->revert_slot = cfg->previous_rom;
  bs->is_committed = !cfg->fw_updated;
  return true;
}

bool mgos_ota_boot_set_state(const struct mgos_ota_boot_state *bs) {
  rboot_config *cfg = get_rboot_config();
  if (cfg == NULL) return false;
  if (bs->active_slot < 0 || bs->active_slot > 1 || bs->revert_slot < 0 ||
      bs->revert_slot > 1) {
    return false;
  }
  cfg->current_rom = bs->active_slot;
  cfg->previous_rom = bs->revert_slot;
  cfg->fw_updated = cfg->is_first_boot = (!bs->is_committed);
  cfg->boot_attempts = 0;
  cfg->user_flags = 0;
  LOG(LL_INFO, ("cur %d prev %d fwu %d", cfg->current_rom, cfg->previous_rom,
                cfg->fw_updated));
  return rboot_set_config(cfg);
}

void mgos_ota_boot_commit(void) {
  struct mgos_ota_boot_state s;
  if (!mgos_ota_boot_get_state(&s) || s.is_committed) return;
  LOG(LL_INFO, ("Committing ROM %d", s.active_slot));
  s.is_committed = true;
  mgos_ota_boot_set_state(&s);
}

void mgos_ota_boot_revert(void) {
  struct mgos_ota_boot_state s;
  if (!mgos_ota_boot_get_state(&s) || s.is_committed) return;
  s.active_slot = (s.active_slot == 0 ? 1 : 0);
  LOG(LL_INFO, ("Update failed, reverting to ROM %d", s.active_slot));
  s.is_committed = true;
  mgos_ota_boot_set_state(&s);
}

bool mgos_ota_is_first_boot(void) {
  return get_rboot_config()->is_first_boot;
}

static const struct mgos_ota_backend_if s_esp_ota_if = {
    .create_ctx = esp_ota_create_ctx,
    .get_status_msg = esp_ota_get_status_msg,
    .begin = esp_ota_begin,
    .file_begin = esp_ota_file_begin,
    .file_data = esp_ota_file_data,
    .file_end = esp_ota_file_end,
    .finalize = esp_ota_finalize,
    .free_ctx = esp_ota_free_ctx,
};

void mgos_ota_backend_init(void) {
  mgos_ota_register_backend(&s_esp_ota_if);
}
