#pragma once
#include <stdint.h>
int spi_flash_read(uint32_t addr, void *dst, uint32_t size);
int spi_flash_write(uint32_t addr, const void *src, uint32_t size);
int spi_flash_erase_sector(uint32_t no);
