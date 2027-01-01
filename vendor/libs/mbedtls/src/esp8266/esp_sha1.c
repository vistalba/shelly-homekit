/*
 * Copyright (c) Shelly-HomeKit Contributors
 * All rights reserved
 *
 * SHA-1 with the functions from wpa_supplicant that are in ROM, WiFi uses them
 * too. Saves 5 KB of flash. Tested by tests/crypto.
 */

#include <string.h>

#include "mbedtls/platform_util.h"
#include "mbedtls/sha1.h"

void SHA1Init(mbedtls_sha1_context *ctx);
void SHA1Update(mbedtls_sha1_context *ctx, const void *data, uint32_t len);
void SHA1Final(unsigned char digest[20], mbedtls_sha1_context *ctx);
void SHA1Transform(uint32_t state[5], const unsigned char data[64]);

void mbedtls_sha1_init(mbedtls_sha1_context *ctx) {
  memset(ctx, 0, sizeof(*ctx));
}

void mbedtls_sha1_free(mbedtls_sha1_context *ctx) {
  if (ctx == NULL) return;
  mbedtls_platform_zeroize(ctx, sizeof(*ctx));
}

void mbedtls_sha1_clone(mbedtls_sha1_context *dst,
                        const mbedtls_sha1_context *src) {
  *dst = *src;
}

int mbedtls_sha1_starts(mbedtls_sha1_context *ctx) {
  SHA1Init(ctx);
  return 0;
}

int mbedtls_sha1_update(mbedtls_sha1_context *ctx, const unsigned char *input,
                        size_t ilen) {
  if (ilen > 0) SHA1Update(ctx, input, ilen);
  return 0;
}

int mbedtls_internal_sha1_process(mbedtls_sha1_context *ctx,
                                  const unsigned char data[64]) {
  SHA1Transform(ctx->state, data);
  return 0;
}

int mbedtls_sha1_finish(mbedtls_sha1_context *ctx, unsigned char output[20]) {
  SHA1Final(output, ctx);
  return 0;
}
