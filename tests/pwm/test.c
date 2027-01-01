// Dimming on ESP8266: the real driver with a simulated timer and pins.
#include <math.h>
#include <stdio.h>

#include "mgos_pwm.h"
#include "stub.h"

static uint32_t out, load;
static void (*isr)(void *);
static int failed;

mgos_timer_id mgos_set_hw_timer(int usecs, int flags, void (*cb)(void *), void *arg) {
  load = usecs * 80;
  isr = cb;
  return 1;
}
void mgos_clear_timer(mgos_timer_id id) {
  isr = NULL;
}
void mgos_gpio_write(int pin, bool level) {
  out = level ? out | BIT(pin) : out & ~BIT(pin);
}
bool mgos_gpio_read_out(int pin) {
  return out & BIT(pin);
}
bool mgos_gpio_set_mode(int pin, int mode) {
  return true;
}
uint32_t reg_read(int reg) {
  return load;
}
void reg_write(int reg, uint32_t value) {
  if (reg == FRC1_LOAD_ADDRESS) load = value;
  if (reg == GPIO_OUT_W1TS_ADDRESS) out |= value;
  if (reg == GPIO_OUT_W1TC_ADDRESS) out &= ~value;
}

// Share of time the pin is on, during 0.1 seconds.
static double duty(int pin) {
  double on = 0, total = 0;
  if (isr == NULL) return mgos_gpio_read_out(pin);
  while (total < 8000000) {
    if (mgos_gpio_read_out(pin)) on += load;
    total += load;
    isr(NULL);
  }
  return on / total;
}

static void check(const char *name, int pin, double want, bool timer) {
  double d = duty(pin);
  bool ok = (want == 0 || want == 1 ? d == want : fabs(d - want) < 0.02) && (isr != NULL) == timer;
  printf("%s %s", ok ? "PASS" : "FAIL", name);
  if (!ok) printf(": %f instead of %f, timer %s", d, want, isr ? "on" : "off");
  printf("\n");
  failed += !ok;
}

static void set(int pin, double d) {
  if (!mgos_pwm_set(pin, 400, d)) {
    printf("FAIL cannot set %d to %f\n", pin, d);
    failed++;
  }
}

int main(void) {
  set(4, 0.5);
  check("50%", 4, 0.5, true);
  set(4, 1);
  check("100% after dimming: no interrupts", 4, 1, false);
  set(4, 0);
  check("off after 100%", 4, 0, false);
  set(4, 1);
  check("100% at once", 4, 1, false);
  set(4, 0.25);
  check("25% after 100%", 4, 0.25, true);
  set(4, 0);
  check("off after dimming", 4, 0, false);
  set(4, 0.3);
  set(5, 0.7);
  set(12, 1);
  check("two dimmed, one on: first", 4, 0.3, true);
  check("two dimmed, one on: second", 5, 0.7, true);
  check("two dimmed, one on: third", 12, 1, true);
  set(4, 1);
  check("first is on now", 4, 1, true);
  check("second has not changed", 5, 0.7, true);
  set(5, 1);
  check("all on", 5, 1, false);
  for (int i = 0; i <= 100; i++) set(4, 1 - i / 100.0);
  check("turned off slowly", 4, 0, false);
  check("others are still on", 12, 1, false);
  mgos_pwm_set(12, 0, 0);
  check("turned off", 12, 0, false);
  printf(failed ? "FAILED\n" : "ALL OK\n");
  return failed != 0;
}
