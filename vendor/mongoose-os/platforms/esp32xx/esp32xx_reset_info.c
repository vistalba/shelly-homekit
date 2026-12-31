#include "mgos_reset_info.h"

#include <string.h>

#include "esp_attr.h"
#include "esp_debug_helpers.h"
#include "esp_memory_utils.h"
#include "esp_private/panic_internal.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#ifdef __XTENSA__
#include "esp_cpu_utils.h"
#include "xtensa_context.h"
#else
#include "riscv/rvruntime-frames.h"
#endif

#define CRASH_MAGIC 0x48535243
#define NUM_BACKTRACE 16

static RTC_NOINIT_ATTR struct mgos_crash_info s_rtc;
static struct mgos_crash_info s_last;
static DRAM_ATTR char s_build[sizeof(s_rtc.build)];
static uint32_t s_time;

/* Flash is possibly not available, so everything here has to be in RAM. */
static IRAM_ATTR uint32_t calc_checksum(const struct mgos_crash_info *ci) {
  const uint32_t *p = (const uint32_t *) ci;
  uint32_t res = 0x1234567;
  while (p < &ci->checksum) res = ((res << 5) | (res >> 27)) ^ *p++;
  return res;
}

static IRAM_ATTR void copy_str(char *dst, const char *src, size_t size) {
  size_t i = 0;
  if (src != NULL && esp_ptr_byte_accessible(src)) {
    for (; i < size - 1 && src[i] != '\0'; i++) dst[i] = src[i];
  }
  for (; i < size; i++) dst[i] = '\0';
}

static IRAM_ATTR void save_backtrace(struct mgos_crash_info *ci,
                                     const void *frame) {
  uint32_t n = 0;
#ifdef __XTENSA__
  const XtExcFrame *f = (const XtExcFrame *) frame;
  ci->pc = f->pc;
  ci->cause = f->exccause;
  ci->vaddr = f->excvaddr;
  esp_backtrace_frame_t bt = {
      .pc = f->pc, .sp = f->a1, .next_pc = f->a0, .exc_frame = frame};
  if (!esp_stack_ptr_is_sane(bt.sp)) return;
  while (n < NUM_BACKTRACE && bt.next_pc != 0) {
    const bool ok = esp_backtrace_get_next_frame(&bt);
    ci->backtrace[n++] = esp_cpu_process_stack_pc(bt.pc);
    if (!ok) break;
  }
#else
  /* No frame pointers. Take everything that looks like a return address. */
  const RvExcFrame *f = (const RvExcFrame *) frame;
  ci->pc = f->mepc;
  ci->cause = f->mcause;
  ci->vaddr = f->mtval;
  ci->backtrace[n++] = f->ra;
  const uint32_t *sp = (const uint32_t *) (f->sp & ~3);
  for (int i = 0; i < 512 && n < NUM_BACKTRACE; i++, sp++) {
    if (!esp_ptr_in_dram(sp)) break;
    if (esp_ptr_executable((const void *) *sp)) ci->backtrace[n++] = *sp;
  }
#endif
  ci->num_backtrace = n;
}

void __real_esp_panic_handler(panic_info_t *info);

IRAM_ATTR void __wrap_esp_panic_handler(panic_info_t *info) {
  struct mgos_crash_info *ci = &s_rtc;
  /* If there is another crash while handling the first one, keep the first. */
  if (ci->magic != CRASH_MAGIC) {
    ci->magic = CRASH_MAGIC;
    ci->uptime = (uint32_t) (esp_timer_get_time() / 1000000);
    ci->time = s_time;
    ci->watchdog = (info->exception == PANIC_EXCEPTION_IWDT ||
                    info->exception == PANIC_EXCEPTION_TWDT);
    ci->num_backtrace = 0;
    copy_str(ci->build, s_build, sizeof(ci->build));
    copy_str(ci->msg, g_panic_abort ? g_panic_abort_details : info->reason,
             sizeof(ci->msg));
    TaskHandle_t t = xTaskGetCurrentTaskHandle();
    copy_str(ci->task, t != NULL ? pcTaskGetName(t) : NULL, sizeof(ci->task));
    ci->checksum = calc_checksum(ci);
    if (info->frame != NULL) {
      save_backtrace(ci, info->frame);
      ci->checksum = calc_checksum(ci);
    }
  }
  __real_esp_panic_handler(info);
}

void mgos_reset_info_init(const char *build) {
  if (s_rtc.magic == CRASH_MAGIC && s_rtc.checksum == calc_checksum(&s_rtc) &&
      s_rtc.num_backtrace <= NUM_BACKTRACE) {
    s_last = s_rtc;
    s_last.build[sizeof(s_last.build) - 1] = '\0';
    s_last.task[sizeof(s_last.task) - 1] = '\0';
    s_last.msg[sizeof(s_last.msg) - 1] = '\0';
  }
  memset(&s_rtc, 0, sizeof(s_rtc));
  strlcpy(s_build, build, sizeof(s_build));
}

enum mgos_reset_reason mgos_get_reset_reason(void) {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:
      return MGOS_RESET_POWER;
    case ESP_RST_EXT:
      return MGOS_RESET_EXTERNAL;
    case ESP_RST_SW:
      return MGOS_RESET_SOFTWARE;
    case ESP_RST_PANIC:
      return MGOS_RESET_CRASH;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
      return MGOS_RESET_WATCHDOG;
    case ESP_RST_BROWNOUT:
      return MGOS_RESET_BROWNOUT;
    default:
      return (s_last.magic == 0 ? MGOS_RESET_UNKNOWN : MGOS_RESET_CRASH);
  }
}

bool mgos_get_crash_info(struct mgos_crash_info *ci) {
  if (s_last.magic == 0) return false;
  *ci = s_last;
  return true;
}

void mgos_reset_info_set_time(uint32_t time) {
  s_time = time;
}
