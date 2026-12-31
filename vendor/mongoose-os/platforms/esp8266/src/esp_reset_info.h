#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_exc.h"

/* Stores information about the crash, see mgos_reset_info.h. */
void esp_save_crash_info(uint32_t cause, const struct regfile *regs);

/* Is it an address after a call instruction? */
bool esp_is_return_addr(uint32_t v);
