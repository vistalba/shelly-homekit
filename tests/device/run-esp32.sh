#!/bin/bash
# Runs ESP32 or ESP32-C3 firmware in Espressif's version of QEMU and tests it.
#
# Usage: sudo tests/device/run-esp32.sh [stock.zip]
#
# Needs: docker, dnsmasq, iproute2, Python modules from requirements.txt, and firmware made by (also with other models)
#   tools/build.sh ShellyPlus2PM RELEASE=0 BUILD_DIR=./build_QEMU MOS_BUILD_FLAGS=--build-var=QEMU=1
#   tools/build.sh ShellyPlus2PM RELEASE=0 BUILD_DIR=./build_QEMU_CRASH \
#     "MOS_BUILD_FLAGS=--build-var=QEMU=1 --build-var=QEMU_CRASH=1"
#
# With stock firmware the test starts with its boot loader, like on a real device,
# and ends with going back to stock.
set -eo pipefail
cd "$(dirname "$0")/../.."
STOCK=$1
PYTHON=${PYTHON:-python3}
IMAGE=$(cat vendor/mongoose-os/platforms/esp32/sdk.version)
IF=shtap0
TMP=$(mktemp -d)
export no_proxy=10.77.0.10 NO_PROXY=10.77.0.10
cleanup() {
  if [ $? != 0 ]; then
    tail -n 80 "$TMP/serial.log" || true
    # Where is it, if there is no output anymore?
    for _ in 1 2 3; do "$PYTHON" tests/device/qemu_regs.py "$TMP/monitor" build_QEMU/objs/*.elf || true; done
  fi
  docker rm -f shelly-qemu >/dev/null 2>&1 || true
  kill $(jobs -p) 2>/dev/null || true
  ip link del $IF 2>/dev/null || true
  rm -rf "$TMP"
}
trap cleanup EXIT
if unzip -p build_QEMU/fw.zip '*manifest.json' | grep -q '"esp32c3"'; then
  QEMU="qemu-riscv32/*/qemu/bin/qemu-system-riscv32"
  # Start it again for every reboot: it would execute old code if there is a different version in the other slot.
  QEMU_ARGS="-no-reboot -machine esp32c3 -global driver=timer.esp32c3.timg,property=wdt_disable,value=true"
else
  QEMU="qemu-xtensa/*/qemu/bin/qemu-system-xtensa"
  QEMU_ARGS="-machine esp32 -m 4M -global driver=timer.esp32.timg,property=wdt_disable,value=true"
fi

ip tuntap add $IF mode tap
ip addr add 10.77.0.1/24 dev $IF
ip link set $IF up
ip addr add 10.77.0.3/24 dev $IF # For OTHER_IP in test_http.py.
export OTHER_IP=10.77.0.3
# Our version of Shelly's update server, see test_esp32.py.
openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj "/O=Test" -keyout "$TMP/ca.key" -out "$TMP/ca.pem" 2>/dev/null
openssl req -newkey rsa:2048 -nodes -subj "/CN=updates.shelly.cloud" -keyout "$TMP/srv.key" 2>/dev/null |
  openssl x509 -req -days 2 -CA "$TMP/ca.pem" -CAkey "$TMP/ca.key" -CAcreateserial -out "$TMP/srv.pem" \
    -extfile <(echo "subjectAltName=DNS:updates.shelly.cloud,DNS:fwcdn.shelly.cloud") 2>/dev/null
dnsmasq -k --no-resolv --no-hosts --address=/shelly.cloud/10.77.0.1 -i $IF --bind-interfaces --except-interface=lo --dhcp-range=10.77.0.10,10.77.0.10,1h \
  --dhcp-option=option:ntp-server,10.77.0.1 --dhcp-leasefile="$TMP/leases" 2>"$TMP/dnsmasq.log" &
"$PYTHON" tests/device/ntp.py 10.77.0.1 &

start() {
  docker rm -f shelly-qemu >/dev/null 2>&1 || true
  "$PYTHON" tests/device/mkflash.py "$TMP/flash.bin" build_QEMU/fw.zip $STOCK
  : >"$TMP/serial.log"
  # shellcheck disable=SC2016,SC2086
  docker run -d --name shelly-qemu --network host --device /dev/net/tun --cap-add NET_ADMIN -v "$TMP:$TMP" \
    --entrypoint bash "$IMAGE" -c 'while $(ls /opt/esp/tools/'"$QEMU"') \
      -nographic '"$QEMU_ARGS"' -drive file='"$TMP"'/flash.bin,if=mtd,format=raw \
      -nic tap,model=open_eth,ifname='$IF',script=no,downscript=no \
      -chardev file,id=serial,path='"$TMP"'/serial.log,append=on -serial chardev:serial \
      -monitor unix:'"$TMP"'/monitor,server,nowait; do :; done' >/dev/null
}

# The emulated ESP32-C3 sometimes loses the interrupt of its timer, nothing runs anymore after that. Probably because
# whether the CPU accepts it is checked twice, and that may change in between (esp32c3_intmatrix.c, esp_cpu.c).
# Seen from outside: the interrupt remains active and the CPU accepts interrupts, but only waits for one.
# A real CPU cannot do that, so it is not the firmware. Everything else is a failure.
frozen() {
  [[ $QEMU = *riscv* ]] || return 1
  local size i regs
  size=$(stat -c %s "$TMP/serial.log")
  for i in 1 2 3; do
    sleep 8
    regs=$("$PYTHON" tests/device/qemu_regs.py "$TMP/monitor" build_QEMU/objs/*.elf) || return 1
    grep -q '^pc=.*esp_cpu_wait_for_intr' <<<"$regs" || return 1
    grep -q '^timer: active=[1-7] enabled=1 threshold=[01]$' <<<"$regs" || return 1
  done
  [ "$(stat -c %s "$TMP/serial.log")" = "$size" ]
}

run() {
  local i
  for i in 1 2 3; do
    start
    for _ in $(seq 90); do curl -sf -m 2 http://10.77.0.10/rpc/Shelly.GetInfo >/dev/null && break; sleep 1; done
    "$PYTHON" -u "$@" && return
    if [ $i = 3 ] || ! frozen; then return 1; fi
    echo "::warning::Emulator has stopped, trying again"
  done
}

run tests/device/test_http.py http://10.77.0.10
run tests/device/test_esp32.py http://10.77.0.10 "$TMP/serial.log" build_QEMU/fw.zip build_QEMU_CRASH/fw.zip $STOCK
