/*
 * Runs the ESP8266 update code against a simulated flash.
 * Used by test_ota.py, results are verified there.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common/cs_dbg.h"
#include "common/mbuf.h"
#include "esp_rboot.h"
#include "mgos_event.h"
#include "mgos_ota.h"
#include "mgos_ota_backend.h"
#include "mgos_ota_source.h"
#include "mgos_ro_vars.h"
#include "mgos_sys_config.h"
#include "mgos_timers.h"
#include "mgos_vfs.h"
#include "mgos_vfs_dev.h"

const char *build_id = "y", *build_version = "0.1", *build_timestamp = "";

static uint8_t *s_flash;
static uint32_t s_flash_size;
static rboot_config s_cfg, s_saved_cfg;
static int s_restarts, s_violations;

int spi_flash_read(uint32_t addr, void *dst, uint32_t size) {
  if (addr % 4 != 0 || size % 4 != 0 || addr + size > s_flash_size) return 1;
  memcpy(dst, s_flash + addr, size);
  return 0;
}
/* As with the real thing, writes can only clear bits. */
int spi_flash_write(uint32_t addr, const void *src, uint32_t size) {
  if (addr % 4 != 0 || size % 4 != 0 || addr + size > s_flash_size) return 1;
  for (uint32_t i = 0; i < size; i++) s_flash[addr + i] &= ((uint8_t *) src)[i];
  return 0;
}
static int erase(uint32_t addr, uint32_t size) {
  if (addr + size > s_flash_size) return 1;
  int cur = s_cfg.current_rom;
#define HITS(a, s) (addr < (a) + (s) && (a) < addr + size)
  if (HITS(s_cfg.roms[cur], s_cfg.roms_sizes[cur]) ||
      HITS(s_cfg.fs_addresses[cur], s_cfg.fs_sizes[cur]) || HITS(0x1000, 0x1000)) {
    printf("ERASING USED AREA %#x %#x\n", addr, size);
    s_violations++;
  }
  memset(s_flash + addr, 0xff, size);
  return 0;
}
int spi_flash_erase_sector(uint32_t no) { return erase(no * 0x1000, 0x1000); }
int SPIEraseBlock(uint32_t no) { return erase(no * 0x10000, 0x10000); }

rboot_config *get_rboot_config(void) { return &s_cfg; }
bool rboot_set_config(rboot_config *cfg) {
  s_saved_cfg = *cfg;
  return true;
}
size_t esp_vfs_dev_sysflash_get_size(struct mgos_vfs_dev *dev) {
  (void) dev;
  return s_flash_size;
}
bool esp_fs_mount2(uint32_t a, uint32_t s, const char *d, const char *t,
                   const char *o, const char *p) { return false; }
bool mgos_vfs_umount(const char *path) { return true; }
bool mgos_vfs_dev_unregister(const char *name) { return true; }
void mgos_wdt_feed(void) {}
size_t mgos_get_free_heap_size(void) { return 20000; }
void mgos_system_restart(void) { s_restarts++; }
void mgos_system_restart_after(int ms) { s_restarts++; }
int mgos_event_trigger(int ev, void *ev_data) { return 0; }
bool mgos_event_register_base(int base, const char *name) { return true; }
bool mgos_file_copy(const char *a, const char *b) { return false; }
char *cs_read_file(const char *path, size_t *size) { return NULL; }
static timer_callback s_timer_cb;
static void *s_timer_arg;
mgos_timer_id mgos_set_timer(int ms, int flags, timer_callback cb, void *arg) {
  s_timer_cb = cb, s_timer_arg = arg;
  return 1;
}
void mgos_clear_timer(mgos_timer_id id) { s_timer_cb = NULL; }
int cs_log_print_prefix(enum cs_log_level level, const char *f, int l) {
  return getenv("V") != NULL && level <= LL_INFO;
}
void cs_log_printf(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vprintf(fmt, ap);
  va_end(ap);
  putchar('\n');
}

static struct mbuf s_mb;
static bool s_eof, s_done;
static int s_result, s_total;
static char s_msg[200];
static int src_read(struct mgos_ota_src_ctx *c, void *buf, int len) {
  int n = mgos_ota_src_read_mbuf(&s_mb, buf, len);
  return (n == 0 && s_eof ? MGOS_UPD_SRC_END_OF_DATA : n);
}
static int src_size(struct mgos_ota_src_ctx *c) { return s_total; }
static void src_close(struct mgos_ota_src_ctx *c, int res, const char *msg) {
  s_done = true;
  s_result = res;
  snprintf(s_msg, sizeof(s_msg), "%s", msg ? msg : "");
}
static const struct mgos_ota_src_if s_src = {src_read, src_close, src_size};

extern bool mgos_ota_common_init(void);

/* args: zip flash_kb slot fw_addr fw_size fs_addr fs_size chunk out.bin */
int main(int argc, char **argv) {
  assert(argc == 10);
  s_flash_size = atoi(argv[2]) * 1024;
  s_flash = malloc(s_flash_size);
  srand(1);
  for (uint32_t i = 0; i < s_flash_size; i++) s_flash[i] = rand();
  const int slot = atoi(argv[3]), chunk = atoi(argv[8]);
  s_cfg.count = 2;
  s_cfg.current_rom = slot;
  s_cfg.previous_rom = !slot;
  s_cfg.roms[slot] = strtoul(argv[4], 0, 0);
  s_cfg.roms_sizes[slot] = strtoul(argv[5], 0, 0);
  s_cfg.fs_addresses[slot] = strtoul(argv[6], 0, 0);
  s_cfg.fs_sizes[slot] = strtoul(argv[7], 0, 0);
  s_cfg.roms[!slot] = 0x8000; /* Something, must be replaced. */
  mgos_ro_vars_set_arch(&mgos_sys_ro_vars, "esp8266");
  mgos_ro_vars_set_app(&mgos_sys_ro_vars, "x");
  mgos_ro_vars_set_fw_version(&mgos_sys_ro_vars, "0.1");
  mgos_ro_vars_set_fw_id(&mgos_sys_ro_vars, "y");
  mgos_sys_config.update.timeout = 600;
  mgos_ota_common_init();
  FILE *fp = fopen(argv[1], "rb");
  assert(fp != NULL);
  fseek(fp, 0, SEEK_END);
  s_total = ftell(fp);
  rewind(fp);
  mbuf_init(&s_mb, 0);
  struct mgos_ota_opts opts = {.timeout = 600, .commit_timeout = 0};
  static int dummy;
  assert(mgos_ota_start(&s_src, &dummy, &opts));
  char *buf = malloc(chunk);
  while (!s_done) {
    size_t n = fread(buf, 1, chunk, fp);
    if (n == 0) s_eof = true;
    if (n > 0) mbuf_append(&s_mb, buf, n);
    int limit = 1000;
    do {
      mgos_ota_process();
    } while (!s_done && s_mb.len > 0 && --limit > 0);
    if (limit == 0) break;
    if (n == 0 && !s_done) break;
  }
  printf("{\"done\": %d, \"result\": %d, \"msg\": \"%s\", \"restarts\": %d, "
         "\"violations\": %d, \"rom\": %d, \"fw\": %u, \"fw_size\": %u, "
         "\"fs\": %u, \"fs_size\": %u, \"flags\": %u, \"first\": %d}\n",
         s_done, s_result, s_msg, s_restarts, s_violations,
         s_saved_cfg.current_rom, s_saved_cfg.roms[!slot],
         s_saved_cfg.roms_sizes[!slot], s_saved_cfg.fs_addresses[!slot],
         s_saved_cfg.fs_sizes[!slot], s_saved_cfg.user_flags,
         s_saved_cfg.is_first_boot);
  fp = fopen(argv[9], "wb");
  fwrite(s_flash, 1, s_flash_size, fp);
  fclose(fp);
  free(buf);
  free(s_flash);
  mbuf_free(&s_mb);
  return 0;
}
