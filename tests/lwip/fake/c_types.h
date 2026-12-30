#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t uint8; typedef uint16_t uint16; typedef uint32_t uint32;
typedef int8_t sint8; typedef int16_t sint16; typedef int16_t sint16_t;
typedef int32_t sint32; typedef uint8_t u8; typedef uint16_t u16;
typedef uint32_t u32;
#define TRUE true
#define FALSE false
#define ICACHE_FLASH_ATTR
#define ICACHE_RODATA_ATTR
#define SHMEM_ATTR
#define STORE_ATTR
#define LOCAL static
#ifndef BIT
#define BIT(n) (1U << (n))
#endif
