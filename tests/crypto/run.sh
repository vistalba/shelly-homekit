#!/bin/bash
# Usage: tests/crypto/run.sh
# Needs docker, qemu-user and Python.
set -eo pipefail
cd "$(dirname "$0")/../.."
IMAGE=$(cat vendor/mongoose-os/platforms/esp8266/sdk.version)
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
mkdir -p "$OUT/stub/common"
printf '#define CS_P_UNIX 1\n#define CS_P_ESP8266 3\n' > "$OUT/stub/common/platform.h"
touch "$OUT/stub/dirent.h"
docker run --rm -v "$PWD:$PWD:ro" -v "$OUT:$OUT" -w "$PWD" --entrypoint bash "$IMAGE" -ec '
  M=vendor/libs/mbedtls
  for v in "" -DMBEDTLS_TEST_GENERIC_MUL; do
    xtensa-lx106-elf-gcc -Os -mlongcalls -nostdlib -static -Wall $v $CFLAGS \
      -DMBEDTLS_CONFIG_FILE="\"mbedtls/mbedtls_config.h\"" -I$M/include -I$M/mbedtls/include -I$M/mbedtls/library \
      -Wl,-Ttext=0x10000 -Wl,--no-check-sections -Wl,--gc-sections -ffunction-sections \
      tests/crypto/bignum.c $M/mbedtls/library/{bignum,bignum_core,constant_time,platform_util}.c -Wl,--start-group -lc -lgcc -Wl,--end-group \
      -o '"$OUT"'/t$v
  done
  # Code in ROM does not depend on its address, emulator cannot have anything at the real one.
  E=vendor/mongoose-os
  xtensa-lx106-elf-objcopy -O binary $E/tools/docker/esp8266/rom.elf '"$OUT"'/rom.bin
  cd '"$OUT"'
  xtensa-lx106-elf-objcopy -I binary -O elf32-xtensa-le -B xtensa --rename-section .data=.rom,contents,alloc,load,readonly,code rom.bin rom.o
  cd - >/dev/null
  xtensa-lx106-elf-gcc -Os -mlongcalls -nostdlib -static -Wall -Wno-unused-function -ffunction-sections -Wl,--gc-sections \
    -DCS_PLATFORM=3 -DMBEDTLS_CONFIG_FILE="\"mbedtls/mbedtls_config.h\"" -I$M/include -I$M/mbedtls/include -I$M/mbedtls/library \
    -I'"$OUT"'/stub -Ivendor/libs/mongoose/include \
    -Wl,-Ttext=0x10000 -Wl,--section-start=.rom=0x20000000 -Wl,--no-check-sections -Wl,-u,_binary_rom_bin_start \
    tests/crypto/hash.c $M/src/esp8266/esp_sha1.c vendor/libs/mongoose/src/esp8266/mg_hash_esp8266.c \
    $M/mbedtls/library/{sha256,platform_util}.c '"$OUT"'/rom.o \
    $(sed -nE "s/^PROVIDE \( (SHA1[A-Za-z]+|MD5[A-Za-z]+|mem(cpy|set|cmp|move)|strlen) = 0x4(\w*) .*/-Wl,--defsym=\1=0x2\3/p" $E/platforms/esp8266/tools/eagle.rom.addr.v6.ld) \
    -Wl,--start-group -lc -lgcc -Wl,--end-group -o '"$OUT"'/hash'
qemu-xtensa -cpu lx106 "$OUT/hash" > "$OUT/out"
python3 - "$OUT/out" <<'P'
import hashlib, sys
data = bytes((i * 7 + (i >> 8) * 13 + 5) & 255 for i in range(1100))
want = []
for n, off in [(n, n % 4) for n in range(261)] + [(1024, o) for o in range(4)]:
    want += [[a, hashlib.new(a, data[off : off + n]).hexdigest()] for a in ("md5", "sha1", "sha1", "sha1", "sha256")]
got = [l.split() for l in open(sys.argv[1])]
assert got == want + [["done"]], next((g, w) for g, w in zip(got, want + [["done"]]) if g != w)
print("PASS", len(want), "hashes")
P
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
