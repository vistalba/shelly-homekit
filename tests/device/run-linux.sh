#!/bin/bash
# Runs firmware as a Linux process, with address and undefined behavior sanitizers, and tests it.
#
# Usage: tests/device/run-linux.sh [ShellyU|ShellyU25|ShellyURGBW2]
#
# Needs: docker, Python modules from requirements.txt and firmware made by tools/build.sh <model>
set -eo pipefail
cd "$(dirname "$0")/../.."
PYTHON=${PYTHON:-python3}
MODEL=${1:-ShellyU}
case $MODEL in
  ShellyU25) TESTS="inputs window_covering" ;;
  ShellyURGBW2) TESTS="light" ;;
  *) TESTS="http garage_door pairing" ;;
esac
URL=http://127.0.0.1:8080
case $TESTS in *pairing*) "$PYTHON" tests/device/srp_fix.py ;; esac
TMP=$(mktemp -d)
trap 'docker rm -f shelly-linux >/dev/null 2>&1; docker run --rm -v "$TMP:/r" --entrypoint rm "$IMAGE" -rf /r/fs /r/app.elf; rm -rf "$TMP"' EXIT
IMAGE=$(cat vendor/mongoose-os/platforms/ubuntu/sdk.version)
cp "build_$MODEL"/objs/shelly-homekit.elf "$TMP/app.elf"
for t in $TESTS; do
  docker rm -f shelly-linux >/dev/null 2>&1 || true
  docker run --rm -v "$TMP:/r" --entrypoint rm "$IMAGE" -rf /r/fs
  cp -r "build_$MODEL"/fs "$TMP/fs"
  docker run -d --name shelly-linux --privileged --network host -v "$TMP:/r" --entrypoint bash "$IMAGE" -c \
    'export ASAN_OPTIONS=detect_leaks=0; chown -R 1000:1000 /r/fs; cd /r && exec ./app.elf -c /r/fs 2>&1' >/dev/null
  for i in $(seq 30); do curl -sf -m 2 $URL/rpc/Shelly.GetInfo >/dev/null && break; sleep 1; done
  "$PYTHON" -u tests/device/test_$t.py $URL || { docker logs --tail 50 shelly-linux; exit 1; }
  if docker logs shelly-linux 2>&1 | grep -E 'runtime error|Sanitizer'; then exit 1; fi
done
