#!/bin/bash
# Sends random data to the HomeKit server.
#
# Usage: tests/homekit/run-fuzz.sh <number of attempts>       always the same data, 4 processes
#        tests/homekit/run-fuzz.sh --time <seconds>           different data every time, for each platform
#
# Data that causes an error is printed. To try it again:
#   base64 -d > /tmp/crash; tests/homekit/build.sh fuzz /tmp/fuzz <platform>; /tmp/fuzz /tmp/crash
set -eo pipefail
cd "$(dirname "$0")/../.."
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
OPTS=(-close_fd_mask=1 -dict=tests/homekit/dict.txt -max_len=3000 -timeout=20)
python3 tests/homekit/seeds.py "$TMP/seeds"
for platform in esp8266 esp32; do tests/homekit/build.sh fuzz "$TMP/$platform" $platform; done

report() {
  tail -30 "$1/log"
  for f in "$1"/{crash,timeout,oom,leak}-*; do
    [ -f "$f" ] && echo "$(basename "$1") $(basename "$f"):" && base64 "$f"
  done
  return 0
}

failed=0
if [ "$1" = --time ]; then
  for platform in esp8266 esp32; do
    mkdir -p "$TMP/$platform-r/corpus"
    "$TMP/$platform" -fork="$(nproc)" "${OPTS[@]}" -max_total_time="$2" -artifact_prefix="$TMP/$platform-r/" \
      "$TMP/$platform-r/corpus" "$TMP/seeds" >"$TMP/$platform-r/log" 2>&1 || failed=1
    report "$TMP/$platform-r"
  done
else
  pids=()
  for run in esp8266-1 esp8266-2 esp32-3 esp32-4; do
    mkdir -p "$TMP/$run/corpus"
    # Addresses of variables get into the data too.
    setarch -R "$TMP/${run%-*}" -seed="${run#*-}" -runs="$1" "${OPTS[@]}" -artifact_prefix="$TMP/$run/" \
      "$TMP/$run/corpus" "$TMP/seeds" >"$TMP/$run/log" 2>&1 &
    pids+=($!)
  done
  for pid in "${pids[@]}"; do wait "$pid" || failed=1; done
  for run in esp8266-1 esp8266-2 esp32-3 esp32-4; do
    if grep '^#.*DONE' "$TMP/$run/log"; then continue; fi
    failed=1
    report "$TMP/$run"
  done
fi
[ $failed = 0 ] && echo PASS || { echo FAIL; exit 1; }
