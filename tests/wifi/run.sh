#!/bin/bash
# Tests of the WiFi settings and of the choice of the access point (-v: with log), uses password and time from mos.yml.
set -e
cd "$(dirname "$0")/../.."
pass=$(sed -n 's/.*"wifi.ap.pass", "\(.*\)"\].*/\1/p' mos.yml)
timeout=$(sed -n 's/.*"shelly.wifi_ap_timeout", "i", \([0-9]*\),.*/\1/p' mos.yml)
out=$(mktemp -d)
trap 'rm -r "$out"' EXIT
g++ -std=c++17 -g -Wall -fsanitize=address,undefined "-DAP_PASS=\"$pass\"" "-DAP_TIMEOUT=$timeout" -DUNUSED_ARG= '-DMGOS_DEFAULT_NAMESERVER=9.9.9.9' \
  -Itests/wifi/stub -Isrc -include mgos.hpp tests/wifi/test.cpp src/shelly_wifi_config.cpp \
  src/wifi_config/shelly_wifi_config_impl.cpp -o "$out/test"
ASAN_OPTIONS=detect_leaks=0 "$out/test"
gcc -std=gnu11 -g -Wall -fsanitize=address,undefined -Itests/wifi/roaming -Ivendor/libs/wifi/include \
  -Ivendor/mongoose-os/include tests/wifi/roaming/test.c vendor/libs/wifi/src/mgos_wifi_sta.c -o "$out/roaming"
"$out/roaming" "$@"
