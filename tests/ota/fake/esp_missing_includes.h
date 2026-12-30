#pragma once
#include <stdint.h>
int SPIEraseBlock(uint32_t no);
#define Cache_Read_Disable_2()
#define Cache_Read_Enable_2()
#define FLASH_SECTOR_SIZE 0x1000
#define BOOT_CONFIG_ADDR 0x1000
#define IRAM
