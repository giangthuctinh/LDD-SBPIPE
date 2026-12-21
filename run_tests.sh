#!/usr/bin/env bash
set -euo pipefail

cd -- "$(dirname -- "$0")"

if (( EUID != 0 )); then
    echo "Chay bang: sudo bash ./run_tests.sh" >&2
    exit 1
fi

if [[ -d /sys/module/sbpipe ]]; then
    echo "sbpipe dang duoc nap. Go module truoc khi chay script." >&2
    exit 1
fi

mkdir -p logs
log_dir=$(mktemp -d logs/run-XXXXXX)
printf 'Thu muc log: %s\n' "$log_dir"

cleanup() {
    local status=$?
    if [[ -d /sys/module/sbpipe ]]; then
        if ! rmmod sbpipe; then
            status=1
        fi
    fi
    exit "$status"
}
trap cleanup EXIT

make 2>&1 | tee "$log_dir/build.log"
gcc -std=c11 -O2 -Wall -Wextra -Werror -pthread \
    tests/stress.c -o tests/stress

insmod ./sbpipe.ko capacity=127
timeout 10s python3 tests/test-wakeup.py 2>&1 | tee "$log_dir/wakeup.log"
timeout 10s python3 -u tests/test-functional.py 2>&1 | tee "$log_dir/functional.log"
rmmod sbpipe

insmod ./sbpipe.ko capacity=4096
timeout 155s ./tests/stress 120 2>&1 | tee "$log_dir/stress.log"
rmmod sbpipe

echo "PASS: wakeup, functional va stress 120 giay"
