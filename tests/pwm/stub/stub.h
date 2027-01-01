#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CS_P_ESP8266 3
#define CS_PLATFORM CS_P_ESP8266
#define IRAM
#define NOINSTR
#define BIT(n) (1U << (n))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define LOG(l, x)
#define ETS_FRC1_INTR_DISABLE()
#define ETS_FRC1_INTR_ENABLE()
#define MGOS_INVALID_TIMER_ID 0
#define MGOS_TIMER_REPEAT 1
#define MGOS_ESP8266_HW_TIMER_NMI 2
#define MGOS_GPIO_MODE_OUTPUT 1

typedef uintptr_t mgos_timer_id;
mgos_timer_id mgos_set_hw_timer(int usecs, int flags, void (*cb)(void *), void *arg);
void mgos_clear_timer(mgos_timer_id id);
void mgos_gpio_write(int pin, bool level);
bool mgos_gpio_read_out(int pin);
bool mgos_gpio_set_mode(int pin, int mode);

enum { FRC1_LOAD_ADDRESS, FRC1_CTRL_ADDRESS, GPIO_OUT_W1TS_ADDRESS, GPIO_OUT_W1TC_ADDRESS, RTC_GPIO_OUT, NUM_REGS };
#define PERIPHS_TIMER_BASEDDR 0
uint32_t reg_read(int reg);
void reg_write(int reg, uint32_t value);
#define RTC_REG_READ(r) reg_read(r)
#define RTC_REG_WRITE(r, v) reg_write(r, v)
#define GPIO_REG_WRITE(r, v) reg_write(r, v)
#define WRITE_PERI_REG(r, v) reg_write(r, v)
#define SET_PERI_REG_MASK(r, m) ((void) (m))
