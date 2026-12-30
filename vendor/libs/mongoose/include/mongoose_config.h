/*
 * Build configuration of the Mongoose 7 networking library.
 *
 * Included by mongoose7/mongoose.h (MG_ARCH_CUSTOM) and by our wrapper header.
 */

#ifndef MGOS_MONGOOSE_CONFIG_H_
#define MGOS_MONGOOSE_CONFIG_H_

#include "common/platform.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <dirent.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

#if CS_PLATFORM != CS_P_UNIX
/* Devices: raw lwIP backend from src/mg_net_lwip.c. */
#define MG_ARCH 0 /* MG_ARCH_CUSTOM */
#define MG_ENABLE_SOCKET 0
#define MG_ENABLE_CUSTOM_MILLIS 1
#define MG_ENABLE_CUSTOM_RANDOM 1
#define MG_PATH_MAX 128
#endif

#define MG_ENABLE_TCPIP 0
/* We have our own: mgos_mg_fs in mgos_http_util.h. */
#define MG_ENABLE_POSIX_FS 0
#define MG_ENABLE_DIRLIST 0
#define MG_ENABLE_IPV6 0
#define MG_ENABLE_SSI 0
#define MG_TLS 0 /* MG_TLS_NONE */

/* Route library messages to the system log. */
#define MG_ENABLE_LOG 0

#undef MG_MAX_HTTP_HEADERS
#define MG_MAX_HTTP_HEADERS 20
#define MG_DATA_SIZE 32

#if CS_PLATFORM == CS_P_ESP8266
#define MG_IO_SIZE 512
#define MG_MAX_RECV_SIZE (8 * 1024)
#else
#define MG_IO_SIZE (2 * 1440) /* 2 x MSS, for efficient sending of files. */
#define MG_MAX_RECV_SIZE (32 * 1024)
#endif

#endif /* MGOS_MONGOOSE_CONFIG_H_ */
