#!/bin/bash
# Tests of the WiFi settings, uses password and time from mos.yml.
set -e
cd "$(dirname "$0")/../.."
pass=$(sed -n 's/.*"wifi.ap.pass", "\(.*\)"\].*/\1/p' mos.yml)
timeout=$(sed -n 's/.*"shelly.wifi_ap_timeout", "i", \([0-9]*\),.*/\1/p' mos.yml)
out=$(mktemp -d)
trap 'rm -r "$out"' EXIT
g++ -std=c++17 -g -Wall -fsanitize=address,undefined "-DAP_PASS=\"$pass\"" "-DAP_TIMEOUT=$timeout" -DUNUSED_ARG= \
  -Itests/wifi/stub -Isrc -include mgos.hpp tests/wifi/test.cpp src/shelly_wifi_config.cpp \
  src/wifi_config/shelly_wifi_config_impl.cpp -o "$out/test"
ASAN_OPTIONS=detect_leaks=0 "$out/test"
