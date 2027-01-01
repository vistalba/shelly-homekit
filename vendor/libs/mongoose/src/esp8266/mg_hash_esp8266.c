/*
 * Copyright (c) Shelly-HomeKit Contributors
 * All rights reserved
 *
 * Replaces hash functions of the library (weak, see mongoose7.c) with what is
 * there anyway: SHA-1 and MD5 are in ROM, SHA-256 is a part of mbedTLS. Saves
 * 8 KB of flash. Tested by tests/crypto.
 */

#include <string.h>

#include "mbedtls/sha256.h"
#include "mongoose7/mongoose.h"

/* From wpa_supplicant, structures are the same. */
void MD5Init(mg_md5_ctx *ctx);
void MD5Update(mg_md5_ctx *ctx, const unsigned char *data, unsigned int len);
void MD5Final(unsigned char digest[16], mg_md5_ctx *ctx);
void SHA1Init(mg_sha1_ctx *ctx);
void SHA1Update(mg_sha1_ctx *ctx, const void *data, uint32_t len);
void SHA1Final(unsigned char digest[20], mg_sha1_ctx *ctx);

void mg_md5_init(mg_md5_ctx *ctx) {
  MD5Init(ctx);
}

void mg_md5_update(mg_md5_ctx *ctx, const unsigned char *data, size_t len) {
  MD5Update(ctx, data, len);
}

void mg_md5_final(mg_md5_ctx *ctx, unsigned char digest[16]) {
  MD5Final(digest, ctx);
  /* ROM only clears the first 4 bytes. */
  memset(ctx, 0, sizeof(*ctx));
}

void mg_sha1_init(mg_sha1_ctx *ctx) {
  SHA1Init(ctx);
}

void mg_sha1_update(mg_sha1_ctx *ctx, const unsigned char *data, size_t len) {
  SHA1Update(ctx, data, len);
}

void mg_sha1_final(unsigned char digest[20], mg_sha1_ctx *ctx) {
  SHA1Final(digest, ctx);
}

_Static_assert(sizeof(mg_sha256_ctx) >= sizeof(mbedtls_sha256_context),
               "context is too small");

void mg_sha256_init(mg_sha256_ctx *ctx) {
  mbedtls_sha256_init((mbedtls_sha256_context *) ctx);
  mbedtls_sha256_starts((mbedtls_sha256_context *) ctx, 0 /* is224 */);
}

void mg_sha256_update(mg_sha256_ctx *ctx, const unsigned char *data,
                      size_t len) {
  mbedtls_sha256_update((mbedtls_sha256_context *) ctx, data, len);
}

void mg_sha256_final(unsigned char digest[32], mg_sha256_ctx *ctx) {
  mbedtls_sha256_finish((mbedtls_sha256_context *) ctx, digest);
  mbedtls_sha256_free((mbedtls_sha256_context *) ctx);
}
