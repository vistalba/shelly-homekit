/*
 * Why the device has been restarted. If it was a crash or the watchdog, there
 * is also information about where it was at this moment. It is kept in the RTC
 * memory, so it is lost when power is lost.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum mgos_reset_reason {
  MGOS_RESET_UNKNOWN = 0,
  MGOS_RESET_POWER = 1,    /* Power on. */
  MGOS_RESET_EXTERNAL = 2, /* Reset pin. */
  MGOS_RESET_SOFTWARE = 3, /* Requested, e.g. after an update. */
  MGOS_RESET_CRASH = 4,
  MGOS_RESET_WATCHDOG = 5, /* Did not react anymore. */
  MGOS_RESET_BROWNOUT = 6, /* Supply voltage too low. */
};

struct mgos_crash_info {
  uint32_t magic;
  uint32_t uptime; /* Seconds. */
  uint32_t time;   /* UNIX time, 0 if not known. */
  uint32_t watchdog;
  uint32_t cause; /* Of the CPU exception, depends on the platform. */
  uint32_t vaddr; /* Address of the access that caused it. */
  uint32_t pc;
  uint32_t num_backtrace;
  uint32_t backtrace[16]; /* Return addresses, there may be wrong ones. */
  char build[64];         /* Of the firmware that crashed. */
  char task[16];
  char msg[80];
  uint32_t checksum;
};

/* Reads what has been stored before the restart. To be called once. */
void mgos_reset_info_init(const char *build);

enum mgos_reset_reason mgos_get_reset_reason(void);

/* Returns false if there is none. */
bool mgos_get_crash_info(struct mgos_crash_info *ci);

/* To be called from time to time, there is no clock at the time of a crash. */
void mgos_reset_info_set_time(uint32_t time);

#ifdef __cplusplus
}
#endif
