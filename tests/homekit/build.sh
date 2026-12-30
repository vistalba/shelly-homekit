#!/bin/bash
# Builds the HomeKit server for the host, with sanitizers.
#  fuzz: sends it random data, needs clang
#  test: fixed scenarios, see test.c
#  limits: values of handlers outside of what characteristics allow, see test_limits.cpp
#  crypto: cryptography with invalid keys and without memory, see test_crypto.c
# Usage: tests/homekit/build.sh fuzz|test|limits|crypto <output> [esp8266|esp32]
# Difference between platforms: the ESP8266 has no assertions, there an error is not noticed. On others the device restarts.
set -eo pipefail
cd "$(dirname "$0")/../.."
PROG=${1:?Usage: $0 fuzz|test|limits|crypto <output> [esp8266|esp32]}
OUT=$(realpath -m "${2:?Usage: $0 fuzz|test|limits|crypto <output> [esp8266|esp32]}")
H=vendor/libs/homekit-adk/HomeKitADK
SRC=(tests/homekit/fuzz.c tests/homekit/crypto.c)
DEF=(-DHAP_IP=1 -DHAP_BLE=0 -DHAP_LOG_LEVEL=0 -DHAP_TESTING -D_GNU_SOURCE)
SAN=address,undefined
if [ "$PROG" = fuzz ]; then DEF+=(-DFUZZ); SAN=fuzzer,$SAN; elif [ "$PROG" = test ]; then SRC+=(tests/homekit/test.c); fi
if [ "${3:-esp8266}" = esp8266 ]; then DEF+=(-DHAP_DISABLE_ASSERTS=1 -DHAP_DISABLE_PRECONDITIONS=1 -DHAP_TLV_NO_LOG=1); fi
ADK=()
for f in $H/HAP/*.c; do case $f in *BLE*) ;; *) ADK+=("$f") ;; esac; done
TMP=$(mktemp -d); trap 'rm -rf "$TMP"' EXIT
# Memory allocations of the server can fail.
cat > "$TMP/alloc.h" <<'H'
#include <stdlib.h>
void* fuzz_realloc(void* p, size_t n);
void* fuzz_calloc(size_t m, size_t n);
#define realloc fuzz_realloc
#define calloc fuzz_calloc
#define malloc(n) fuzz_realloc(NULL, n)
H
FLAGS=(-g -O1 -w -std=gnu11 -fno-sanitize-recover=all "-fsanitize=$SAN" -fno-sanitize=alignment -fno-omit-frame-pointer "${DEF[@]}"
  -I$H/HAP -I$H/PAL -I$H/PAL/Mock -I$H/External/Base64 -I$H/External/HTTP -I$H/External/JSON -I$H/Tests/Harness)
o() { mkdir -p "$TMP/$1"; local d=$1; shift; printf '%s\0' "${FILES[@]}" | (cd "$TMP/$d"; xargs -0 -P"$(nproc)" -I{} sh -c 'f=$1; shift; '"${CC:-clang}"' "$@" -c "$f" -o "$(basename "$f").o"' _ {} "$@"); }
ABS=(); for f in "${FLAGS[@]}"; do case $f in -I*) ABS+=("-I$PWD/${f#-I}") ;; *) ABS+=("$f") ;; esac; done
if [ "$PROG" = crypto ]; then
  M=vendor/libs/mbedtls/mbedtls
  FILES=("$PWD/$H/PAL/Crypto/MbedTLS/HAPMbedTLS.c" "$PWD"/$M/library/*.c)
  o adk "${ABS[@]}" -include "$TMP/alloc.h" -I"$PWD/$M/../include" -I"$PWD/$M/include" -I"$PWD/$M/library"
  FILES=("$PWD/tests/homekit/test_crypto.c" "$PWD"/$H/PAL/*.c "$PWD"/$H/PAL/HAPBase*.c)
  o rest "${ABS[@]}"
  ${CC:-clang} "-fsanitize=$SAN" "$TMP"/*/*.o -lm -o "$OUT"
  exit
fi
FILES=(); for f in "${ADK[@]}"; do FILES+=("$PWD/$f"); done
o adk "${ABS[@]}" -include "$TMP/alloc.h"
FILES=(); for f in "${SRC[@]}" $H/PAL/*.c $H/External/*/*.c $H/Tests/Harness/TemplateDB.c \
  $H/PAL/Mock/HAPPlatform{AccessorySetup,AccessorySetupDisplay,AccessorySetupNFC,Clock,KeyValueStore,Log,RandomNumber,RunLoop,ServiceDiscovery,TCPStreamManager,Timer,MFiTokenAuth,MFiHWAuth}.c; do
  FILES+=("$PWD/$f"); done
o rest "${ABS[@]}"
if [ "$PROG" = limits ]; then
  mkdir "$TMP/stub"
  echo '#define UNUSED_ARG __attribute__((unused))' > "$TMP/stub/mgos_utils.hpp"
  CXXFLAGS=("${FLAGS[@]/-std=gnu11/-std=gnu++11}" -fno-sanitize=vptr "-I$TMP/stub" -Ivendor/libs/homekit-adk/include)
  for f in tests/homekit/test_limits.cpp vendor/libs/homekit-adk/src/mgos_hap_{chars,service}.cpp; do
    ${CXX:-clang++} "${CXXFLAGS[@]}" -c "$f" -o "$TMP/rest/$(basename "$f").o"
  done
  ${CXX:-clang++} "-fsanitize=$SAN" "$TMP"/*/*.o -lm -o "$OUT"
  exit
fi
${CC:-clang} "-fsanitize=$SAN" "$TMP"/*/*.o -lm -o "$OUT"
