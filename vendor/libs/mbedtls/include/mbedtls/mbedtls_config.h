/*
 * Copyright (c) Shelly-HomeKit Contributors
 * All rights reserved
 *
 * mbedTLS configuration, replaces the one that comes with the library.
 *
 * Only what the firmware needs is enabled: HomeKit pairing and session
 * encryption, checksums. In particular, there is no TLS and no X.509.
 */

#pragma once

#define MBEDTLS_HAVE_ASM
/* There is no such function on ESP8266 and it's only used by the tests. */
#define MBEDTLS_NO_UDBL_DIVISION

/* HAP pair-setup: SRP (3072 bit), HKDF, SHA-512. */
#define MBEDTLS_BIGNUM_C
#define MBEDTLS_HKDF_C
#define MBEDTLS_MD_C
#define MBEDTLS_SHA512_C

/* HAP pair-verify: X25519. */
#define MBEDTLS_ECP_C
#define MBEDTLS_ECP_DP_CURVE25519_ENABLED
#define MBEDTLS_ECDH_C

/* HAP session. */
#define MBEDTLS_CHACHA20_C
#define MBEDTLS_POLY1305_C
#define MBEDTLS_CHACHAPOLY_C

/* HAP: accessory setup info. */
#define MBEDTLS_AES_C
#define MBEDTLS_AES_ROM_TABLES
#define MBEDTLS_AES_FEWER_TABLES
#define MBEDTLS_CIPHER_MODE_CTR
#define MBEDTLS_PKCS5_C

/* Also used by OTA and config. */
#define MBEDTLS_SHA1_C
#define MBEDTLS_SHA256_C
#define MBEDTLS_SHA224_C
#ifdef __xtensa__
/* ESP8266 has it in ROM, see sha1_alt.h. */
#define MBEDTLS_SHA1_ALT
#endif

/*
 * Exponents used by SRP are 256 to 512 bits long. The table takes 2^N numbers
 * of 384 bytes each, so this is a compromise between speed and heap usage.
 */
#define MBEDTLS_MPI_WINDOW_SIZE 3
#define MBEDTLS_MPI_MAX_SIZE 512

#if defined(__xtensa__) && !defined(MBEDTLS_TEST_GENERIC_MUL)
#include "mbedtls/bn_mul_lx106.h"
#endif
