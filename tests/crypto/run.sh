#!/bin/bash
# Usage: tests/crypto/run.sh
# Needs docker, qemu-user and Python.
set -eo pipefail
cd "$(dirname "$0")/../.."
IMAGE=$(cat vendor/mongoose-os/platforms/esp8266/sdk.version)
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
docker run --rm -v "$PWD:$PWD:ro" -v "$OUT:$OUT" -w "$PWD" --entrypoint bash "$IMAGE" -ec '
  M=vendor/libs/mbedtls
  for v in "" -DMBEDTLS_TEST_GENERIC_MUL; do
    xtensa-lx106-elf-gcc -Os -mlongcalls -nostdlib -static -Wall $v $CFLAGS \
      -DMBEDTLS_CONFIG_FILE="\"mbedtls/mbedtls_config.h\"" -I$M/include -I$M/mbedtls/include -I$M/mbedtls/library \
      -Wl,-Ttext=0x10000 -Wl,--no-check-sections -Wl,--gc-sections -ffunction-sections \
      tests/crypto/bignum.c $M/mbedtls/library/{bignum,bignum_core,constant_time,platform_util}.c -Wl,--start-group -lc -lgcc -Wl,--end-group \
      -o '"$OUT"'/t$v
  done'
for t in "$OUT"/t*; do
  start=$(date +%s%N)
  qemu-xtensa -cpu lx106 "$t" > "$OUT/out"
  echo "$(basename "$t"): $((($(date +%s%N) - start) / 1000000)) ms"
  python3 - "$OUT/out" <<'P'
import sys
v = [l.split() for l in open(sys.argv[1])]
assert v[-1] == ["done"] and len(v) == 25, v[-1]
for i in range(0, 24, 4):
    n, a, e, x = (int(l[1], 16) for l in v[i : i + 4])
    assert pow(a, e, n) == x, f"wrong result {i // 4}"
print("PASS")
P
done
