#!/bin/bash
# Builds LwIP of the ESP8266 for the host, with a fuzzer that sends it packets.
# Usage: tests/lwip/build.sh <output> [<lwip dir>]
set -eo pipefail
cd "$(dirname "$0")/../.."
OUT=$(realpath -m "${1:?Usage: $0 <output>}")
L=${2:-vendor/libs/lwip/src/esp8266/sdk_lwip}
TMP=$(mktemp -d); trap 'rm -rf "$TMP"' EXIT
# On the ESP8266 "long" has 32 bits.
mkdir "$TMP/arch"
sed 's/unsigned *long *u32_t/uint32_t u32_t/; s/signed *long *s32_t/int32_t s32_t/; s/unsigned long *mem_ptr_t/uintptr_t mem_ptr_t/' \
  $L/include/arch/cc.h > "$TMP/arch/cc.h"
# Defines are the same as in vendor/libs/lwip/mos.yml
gcc -g -O1 -w -std=gnu99 -fsanitize=address,undefined -fno-sanitize=alignment \
  -DEBUF_LWIP=1 -DLWIP_OPEN_SRC=1 -DPBUF_RSV_FOR_WLAN=1 -DLWIP_RAND=os_random -DTCP_MSL=5000 -DTCP_MSS=1460 \
  -DTCP_WND=2920 -DMEMP_NUM_TCP_PCB=20 -DLWIP_DNS_NO_CLIENT=1 \
  -I"$TMP" -Itests/lwip/fake -I$L/include tests/lwip/fuzz.c \
  $(ls $L/src/core/*.c $L/src/core/ipv4/*.c | grep -vE '/(mdns|sntp|sys_arch)\.c') \
  $L/src/netif/etharp.c $L/src/app/dhcpserver.c -o "$OUT"
