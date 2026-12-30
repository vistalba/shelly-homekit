#!/bin/bash
# Builds LwIP of the ESP8266 for the host, with a program from this directory:
#  fuzz: sends it all kinds of packets
#  http: runs Mongoose on top of it, see test_http.py
# Usage: tests/lwip/build.sh fuzz|http <output> [<lwip dir>]
set -eo pipefail
cd "$(dirname "$0")/../.."
PROG=${1:?Usage: $0 fuzz|http <output>}
OUT=$(realpath -m "${2:?Usage: $0 fuzz|http <output>}")
L=${3:-vendor/libs/lwip/src/esp8266/sdk_lwip}
TMP=$(mktemp -d); trap 'rm -rf "$TMP"' EXIT
# On the ESP8266 "long" has 32 bits.
mkdir "$TMP/arch"
sed 's/unsigned *long *u32_t/uint32_t u32_t/; s/signed *long *s32_t/int32_t s32_t/; s/unsigned long *mem_ptr_t/uintptr_t mem_ptr_t/' \
  $L/include/arch/cc.h > "$TMP/arch/cc.h"
EXTRA=()
if [ "$PROG" = http ]; then
  M=vendor/libs/mongoose
  EXTRA=(-DCS_PLATFORM=3 -D_GNU_SOURCE -I$M/include -Ivendor/mongoose-os/include $M/src/mongoose7.c $M/src/mg_net_lwip.c vendor/mongoose-os/src/common/mg_str.c)
fi
# Defines are the same as in vendor/libs/lwip/mos.yml
gcc -g -O1 -w -std=gnu99 -fsanitize=address,undefined -fno-sanitize=alignment \
  -DEBUF_LWIP=1 -DLWIP_OPEN_SRC=1 -DPBUF_RSV_FOR_WLAN=1 -DLWIP_RAND=os_random -DTCP_MSL=5000 -DTCP_MSS=1460 \
  -DTCP_WND=2920 -DMEMP_NUM_TCP_PCB=20 -DLWIP_DNS_NO_CLIENT=1 \
  -I"$TMP" -Itests/lwip/fake -I$L/include "tests/lwip/$PROG.c" "${EXTRA[@]}" \
  $(ls $L/src/core/*.c $L/src/core/ipv4/*.c | grep -vE '/(mdns|sntp|sys_arch)\.c') \
  $L/src/netif/etharp.c $L/src/app/dhcpserver.c -o "$OUT"
