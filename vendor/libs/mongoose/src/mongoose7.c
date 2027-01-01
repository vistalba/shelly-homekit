/*
 * Builds the Mongoose 7 library.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "mongoose_config.h"

/* Defined by sys/param.h, the library has a function by this name. */
#undef roundup

#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wformat"

#include "mongoose7/mongoose.h"

#if CS_PLATFORM == CS_P_ESP8266
/* Replaced by src/esp8266/mg_hash_esp8266.c, linker drops these. */
#pragma weak mg_md5_init
#pragma weak mg_md5_update
#pragma weak mg_md5_final
#pragma weak mg_sha1_init
#pragma weak mg_sha1_update
#pragma weak mg_sha1_final
#pragma weak mg_sha256_init
#pragma weak mg_sha256_update
#pragma weak mg_sha256_final
#endif

#include "mongoose7/mongoose.c"
