#pragma once
#include <stdbool.h>
#include "c_types.h"
#define MAX_ROMS 2
typedef struct {
  uint8 magic, version, mode, current_rom, gpio_rom, count, previous_rom,
      is_first_boot, boot_attempts, fw_updated, padding[2];
  uint32 roms[MAX_ROMS], roms_sizes[MAX_ROMS], fs_addresses[MAX_ROMS],
      fs_sizes[MAX_ROMS], user_flags;
} rboot_config;
rboot_config *get_rboot_config(void);
bool rboot_set_config(rboot_config *cfg);
