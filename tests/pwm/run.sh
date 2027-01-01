#!/bin/bash
# Test of dimming on ESP8266.
set -e
cd "$(dirname "$0")/../.."
out=$(mktemp -d)
trap 'rm -r "$out"' EXIT
mkdir -p "$out/inc/common"
for h in esp_missing_includes.h user_interface.h common/cs_dbg.h mgos_gpio.h mgos_timers.h mgos_utils.h esp_hw_timers.h; do
  echo '#include "stub.h"' > "$out/inc/$h"
done
gcc -std=gnu11 -g -Wall -fsanitize=address,undefined -include stub.h -I"$out/inc" -Itests/pwm/stub \
  -Ivendor/libs/pwm/include tests/pwm/test.c "${1:-vendor/libs/pwm/src/esp8266/esp_pwm.c}" -lm -o "$out/test"
ASAN_OPTIONS=detect_leaks=0 "$out/test"
