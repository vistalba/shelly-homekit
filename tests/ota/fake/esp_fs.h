#pragma once
#include <stdbool.h>
#include <stdint.h>
bool esp_fs_mount2(uint32_t addr, uint32_t size, const char *dev,
                   const char *type, const char *opts, const char *path);
