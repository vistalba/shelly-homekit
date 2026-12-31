#include "esp_reset_info.h"

#include <stdlib.h>
#include <string.h>

#include <user_interface.h>

#include "mgos_reset_info.h"
#include "mgos_time.h"

#include "esp_hw.h"
#include "esp_missing_includes.h"

#define CRASH_MAGIC 0x48535243
#define NUM_BACKTRACE 16
/* In blocks of 4 bytes. The first 64 are used by the SDK, there are 192. */
#define RTC_OFFSET 64

_Static_assert(sizeof(struct mgos_crash_info) <= 128 * 4, "too big");

static struct mgos_crash_info *s_last;
static const char *s_build = "";
static uint32_t s_time;

static uint32_t calc_checksum(const struct mgos_crash_info *ci) {
  const uint32_t *p = (const uint32_t *) ci;
  uint32_t res = 0x1234567;
  while (p < &ci->checksum) res = ((res << 5) | (res >> 27)) ^ *p++;
  return res;
}

void esp_save_crash_info(uint32_t cause, const struct regfile *regs) {
  struct mgos_crash_info ci;
  memset(&ci, 0, sizeof(ci));
  ci.magic = CRASH_MAGIC;
  ci.uptime = (uint32_t) (mgos_uptime_micros() / 1000000);
  ci.time = s_time;
  ci.watchdog = (cause == EXCCAUSE_SW_WDT || cause == EXCCAUSE_HW_WDT);
  ci.cause = cause;
  ci.pc = (cause == EXCCAUSE_ABORT ? regs->a[0] : regs->pc);
  if (cause < EXCCAUSE_ABORT) ci.vaddr = RSR(EXCVADDR);
  strncpy(ci.build, s_build, sizeof(ci.build) - 1);
  strncpy(ci.msg,
          ci.watchdog ? "Watchdog"
                      : (cause == EXCCAUSE_ABORT ? "abort()" : "Exception"),
          sizeof(ci.msg) - 1);
  ci.backtrace[ci.num_backtrace++] = regs->a[0];
  /* No frame pointers. Take everything that looks like a return address. */
  const uint32_t *p = (const uint32_t *) (regs->a[1] & ~3);
  if (p >= (const uint32_t *) 0x3ffe8000) {
    for (; p < (const uint32_t *) 0x40000000; p++) {
      if (ci.num_backtrace == NUM_BACKTRACE) break;
      if (esp_is_return_addr(*p)) ci.backtrace[ci.num_backtrace++] = *p;
    }
  }
  ci.checksum = calc_checksum(&ci);
  system_rtc_mem_write(RTC_OFFSET, &ci, sizeof(ci));
}

void mgos_reset_info_init(const char *build) {
  struct mgos_crash_info ci;
  s_build = build;
  if (!system_rtc_mem_read(RTC_OFFSET, &ci, sizeof(ci)) ||
      ci.magic != CRASH_MAGIC) {
    return;
  }
  if (ci.checksum == calc_checksum(&ci) && ci.num_backtrace <= NUM_BACKTRACE) {
    s_last = (struct mgos_crash_info *) malloc(sizeof(ci));
    if (s_last != NULL) *s_last = ci;
  }
  memset(&ci, 0, sizeof(ci));
  system_rtc_mem_write(RTC_OFFSET, &ci, sizeof(ci));
}

enum mgos_reset_reason mgos_get_reset_reason(void) {
  if (s_last != NULL) {
    return (s_last->watchdog ? MGOS_RESET_WATCHDOG : MGOS_RESET_CRASH);
  }
  switch (system_get_rst_info()->reason) {
    case REASON_DEFAULT_RST:
      return MGOS_RESET_POWER;
    case REASON_EXT_SYS_RST:
      return MGOS_RESET_EXTERNAL;
    case REASON_SOFT_RESTART:
      return MGOS_RESET_SOFTWARE;
    case REASON_EXCEPTION_RST:
      return MGOS_RESET_CRASH;
    case REASON_WDT_RST:
    case REASON_SOFT_WDT_RST:
      return MGOS_RESET_WATCHDOG;
    default:
      return MGOS_RESET_UNKNOWN;
  }
}

bool mgos_get_crash_info(struct mgos_crash_info *ci) {
  if (s_last == NULL) return false;
  *ci = *s_last;
  return true;
}

void mgos_reset_info_set_time(uint32_t time) {
  s_time = time;
}
