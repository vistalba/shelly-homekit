#!/bin/bash
# Sends random packets to LwIP of the ESP8266, different ones every time, on all CPUs.
# Usage: tests/lwip/run-random.sh <seconds>
set -eo pipefail
cd "$(dirname "$0")/../.."
FUZZ=$(mktemp)
tests/lwip/build.sh fuzz "$FUZZ"
END=$((SECONDS + ${1:?Usage: $0 <seconds>}))
run() {
  while [ $SECONDS -lt $END ]; do
    # Run it with the same number again to get the same error.
    seed=$(od -An -N4 -tu4 /dev/urandom | tr -d ' ')
    echo "seed $seed"
    "$FUZZ" "$seed" 1000000
  done
}
pids=()
for ((i = 0; i < $(nproc); i++)); do
  run &
  pids+=($!)
done
for pid in "${pids[@]}"; do wait "$pid"; done
