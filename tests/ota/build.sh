#!/bin/bash
# Usage: tests/ota/build.sh <generated files dir, e.g. build_Shelly1/gen> <output>
set -eo pipefail
cd "$(dirname "$0")/../.."
M=vendor/mongoose-os; L=vendor/libs
FROZEN=$(find $M/src $L -name frozen.c | head -1)
gcc -g -O1 -fsanitize=address,undefined -w -std=gnu99 -D_GNU_SOURCE \
  -DCS_PLATFORM=1 -include dirent.h -include stdint.h -include stdarg.h -DMGOS_SDK_BUILD -DFW_ARCHITECTURE=esp8266 \
  -Itests/ota/fake -I"$1" -I$M/include -I$M/src \
  -I$(dirname "$(find $M $L -name frozen.h | head -1)") \
  -I$L/ota-common/include -I$L/ota-common/src -I$L/mongoose/include -I$L/vfs-common/include -I$L/core/include \
  -I$L/mbedtls/include -I$L/mbedtls/mbedtls/include \
  tests/ota/test_ota.c $L/ota-common/src/mgos_ota_core.c \
  $L/ota-common/src/esp8266/esp_ota_backend.c \
  $M/platforms/esp8266/src/esp_flash_writer.c \
  $M/src/common/{mbuf,mg_str,str_util,cs_crc32,cs_hex,cs_time}.c "$FROZEN" "$1"/mgos_ro_vars.c "$1"/mgos_config.c $M/src/mgos_config_util.c $M/src/common/json_utils.c \
  $L/mbedtls/mbedtls/library/{sha1,sha256,platform_util,platform}.c -lm -o "$2"
