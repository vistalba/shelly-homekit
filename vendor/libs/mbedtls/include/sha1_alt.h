/*
 * Copyright (c) Shelly-HomeKit Contributors
 * All rights reserved
 *
 * SHA-1 of ESP8266 is in ROM, see src/esp8266/esp_sha1.c.
 */

#pragma once

/* Same as SHA1_CTX of wpa_supplicant. */
typedef struct mbedtls_sha1_context {
  uint32_t state[5];
  uint32_t count[2];
  unsigned char buffer[64];
} mbedtls_sha1_context;
