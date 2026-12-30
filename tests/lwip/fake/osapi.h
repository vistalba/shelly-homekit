#pragma once
#include "c_types.h"
#define os_memcpy memcpy
#define os_memcmp memcmp
#define os_memset memset
#define os_memmove memmove
#define os_strlen strlen
#define os_strcpy strcpy
#define os_strncpy strncpy
#define os_strcmp strcmp
#define os_bzero(p, n) memset(p, 0, n)
#define os_printf(...) (void) 0
#define ets_printf(...) (void) 0
#define os_intr_lock() (void) 0
#define os_intr_unlock() (void) 0
uint32_t os_random(void);
void system_get_string_from_flash(const void *src, void *dst, uint8_t len);
void *test_alloc(size_t n);
#define os_malloc test_alloc
#define os_zalloc test_alloc
#define os_free free
#define mem_malloc test_alloc
#define mem_zalloc test_alloc
#define mem_calloc(n, s) test_alloc((n) * (s))
#define mem_realloc realloc
#define mem_free free
#define APB_CLK_FREQ 80000000
#define TIMER_CLK_FREQ (APB_CLK_FREQ >> 8)
typedef void (*ETSTimerFunc)(void *arg);
typedef struct { ETSTimerFunc cb; void *arg; } os_timer_t, ETSTimer;
#define os_timer_disarm(t) (void) 0
#define os_timer_setfn(t, f, a) (void) 0
#define os_timer_arm(t, ms, r) (void) 0
#define RTC_REG_READ(x) 0
#define NOW() 0
