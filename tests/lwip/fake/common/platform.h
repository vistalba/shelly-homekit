#pragma once
#define CS_P_UNIX 1
#define CS_P_ESP32 15
#define CS_P_ESP8266 3
#define PRINTF_LIKE(f, a) __attribute__((format(printf, f, a)))
#define WEAK __attribute__((weak))
