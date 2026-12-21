#!/usr/bin/env bash

set -euo pipefail

cd -- "$(dirname -- "$0")"

if (( EUID != 0 )); then
    echo "Chay bang sudo bash ./run_tests.sh"
    exit 1
fi

if [[ -d /sys/module/sbpipe ]]; then
    echo "Module sbpipe dang duoc nap"
    exit 1
fi

for cmd in make gcc python3 timeout insmod rmmod \
           dmesg udevadm tee grep; do
    if ! command -v "$cmd" >/dev/null; then
        echo "FAIL: thieu lenh $cmd"
        exit 1
    fi
done

mkdir -p logs

log_dir=$(mktemp -d logs/run-XXXXXX)

echo "Thu muc log: $log_dir"

cleanup() {
    local status=$?

    if [[ -d /sys/module/sbpipe ]]; then
        if ! rmmod sbpipe; then
            status=1
        fi
    fi

    if [[ -n "${monitor_pid:-}" ]]; then
        kill "$monitor_pid" 2>/dev/null || true
        wait "$monitor_pid" 2>/dev/null || true
    fi

    exit "$status"
}

trap cleanup EXIT

# theo doi kernel log moi trong qua trinh test
dmesg --follow-new > "$log_dir/dmesg.log" 2>&1 &
monitor_pid=$!

sleep 0.3

if ! kill -0 "$monitor_pid" 2>/dev/null; then
    echo "FAIL: khong doc duoc kernel log"
    exit 1
fi

echo "BUILD"

make clean 2>&1 | tee "$log_dir/clean.log"

make 2>&1 | tee "$log_dir/build.log"

gcc -std=c11 -O2 -Wall -Wextra -Werror -pthread \
    tests/stress.c -o tests/stress

echo "LIFECYCLE"

timeout 30s bash tests/test-lifecycle.sh 2>&1 |
    tee "$log_dir/lifecycle.log"

echo "LOAD MODULE"

insmod ./sbpipe.ko capacity=127
udevadm settle

[[ -c /dev/sbpipe0 ]]
[[ -c /dev/sbpipe1 ]]

echo "WAKEUP"

timeout 10s python3 -u tests/test-wakeup.py 2>&1 |
    tee "$log_dir/wakeup.log"

echo "FUNCTIONAL"

timeout 10s python3 -u tests/test-functional.py 2>&1 |
    tee "$log_dir/functional.log"

echo "BLOCKING"

timeout 20s python3 -u tests/test-blocking.py 2>&1 |
    tee "$log_dir/blocking.log"

echo "SIGNAL"

timeout 15s python3 -u tests/test-signal.py 2>&1 |
    tee "$log_dir/signal.log"

rmmod sbpipe
udevadm settle

echo "STRESS TEST"

insmod ./sbpipe.ko capacity=4096
udevadm settle

timeout 155s ./tests/stress 120 2>&1 |
    tee "$log_dir/stress.log"

rmmod sbpipe
udevadm settle

echo "CLEANUP"

[[ ! -d /sys/module/sbpipe ]]
[[ ! -e /dev/sbpipe0 ]]
[[ ! -e /dev/sbpipe1 ]]
[[ ! -d /sys/class/sbpipe ]]

if grep -qw sbpipe /proc/devices; then
    echo "FAIL: major number chua duoc giai phong"
    exit 1
fi

echo "PASS: tai nguyen da duoc giai phong"

# dung theo doi sau khi go module
sleep 1

if ! kill -0 "$monitor_pid" 2>/dev/null; then
    echo "FAIL: kernel log monitor da dung"
    exit 1
fi

kill "$monitor_pid"
wait "$monitor_pid" 2>/dev/null || true
monitor_pid=""

echo "KERNEL LOG"

if ! grep -q 'sbpipe: module loaded' "$log_dir/dmesg.log"; then
    echo "FAIL: khong thu duoc log nap module"
    exit 1
fi

if ! grep -q 'sbpipe: module unloaded' "$log_dir/dmesg.log"; then
    echo "FAIL: khong thu duoc log go module"
    exit 1
fi

if grep -Ein 'BUG:|Oops:|WARNING:|KASAN:|KCSAN:|kernel panic|general protection fault' \
    "$log_dir/dmesg.log" > "$log_dir/kernel-errors.log"; then

    cat "$log_dir/kernel-errors.log"
    echo "FAIL: phat hien canh bao hoac loi kernel"
    exit 1
fi

echo "PASS: khong phat hien BUG, Oops hoac WARNING"

echo "FINAL RESULT"

echo "PASS: lifecycle"
echo "PASS: wakeup"
echo "PASS: functional"
echo "PASS: blocking"
echo "PASS: signal"
echo "PASS: stress 120 giay"
echo "PASS: cleanup"
echo "PASS: kernel log"

echo "ALL TESTS PASSED"
echo "Logs: $log_dir"
