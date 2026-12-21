#!/usr/bin/env bash

set -euo pipefail

cd -- "$(dirname -- "$0")"

export LC_ALL=C

if (( EUID != 0 )); then
    echo "Chay bang sudo bash ./run_tests.sh"
    exit 1
fi

if [[ -d /sys/module/sbpipe ]]; then
    echo "FAIL: module sbpipe dang duoc nap"
    exit 1
fi

for cmd in make gcc timeout insmod rmmod dmesg \
    udevadm tee grep patch stdbuf awk lsmod; do

    if ! command -v "$cmd" >/dev/null; then
        echo "FAIL: thieu lenh $cmd"
        exit 1
    fi
done

mkdir -p logs

log_dir=$(mktemp -d logs/run-XXXXXX)
monitor_pid=""
mutant_dir=""

echo "Thu muc log: $log_dir"

cleanup() {
    local status=$?

    if [[ -d /sys/module/sbpipe ]]; then
        rmmod sbpipe || status=1
    fi

    if [[ -n "$monitor_pid" ]]; then
        kill "$monitor_pid" 2>/dev/null || true
        wait "$monitor_pid" 2>/dev/null || true
    fi

    if [[ -n "$mutant_dir" && -d "$mutant_dir" ]]; then
        rm -rf -- "$mutant_dir"
    fi

    if (( status != 0 )); then
        echo "TEST FAILED"
        echo "Logs: $log_dir"
    fi

    exit "$status"
}

trap cleanup EXIT

check_removed() {
    [[ ! -d /sys/module/sbpipe ]]
    [[ ! -e /dev/sbpipe0 ]]
    [[ ! -e /dev/sbpipe1 ]]
    [[ ! -d /sys/class/sbpipe ]]

    if grep -qw sbpipe /proc/devices; then
        echo "FAIL: major number chua duoc giai phong"
        exit 1
    fi
}

load_module() {
    insmod "$1" capacity="$2"

    udevadm settle

    [[ -c /dev/sbpipe0 ]]
    [[ -c /dev/sbpipe1 ]]

    [[ "$(cat /sys/module/sbpipe/parameters/capacity)" == "$2" ]]
}

unload_module() {
    rmmod sbpipe
    udevadm settle
    check_removed
}

echo "========== ENVIRONMENT =========="

{
    uname -a
    nproc
    gcc --version
    make --version
} | tee "$log_dir/environment.log"

echo "========== BUILD DRIVER =========="

make clean 2>&1 | tee "$log_dir/clean.log"

make 2>&1 | tee "$log_dir/build.log"

if grep -Ei 'warning:|error:' "$log_dir/build.log"; then
    echo "FAIL: driver build co warning hoac error"
    exit 1
fi

echo "========== BUILD TESTS =========="

# bien dich cac chuong trinh kiem thu
for name in test-functional test-wakeup test-blocking \
            test-signal stress; do

    echo "Building tests/$name.c"

    gcc -std=c11 -O2 -Wall -Wextra -Werror -pthread \
        "tests/$name.c" -o "tests/$name" \
        2>&1 | tee "$log_dir/build-$name.log"
done

echo "PASS: bien dich thanh cong"

# tao ban mutant trong thu muc tam
echo "========== BUILD MUTANT =========="

mutant_dir=$(mktemp -d /tmp/sbpipe-mutant-XXXXXX)

cp sbpipe.c Makefile "$mutant_dir/"

patch --batch -d "$mutant_dir" -p1 \
    < mutant/hold-mutex.patch \
    2>&1 | tee "$log_dir/mutant-patch.log"

make -C "$mutant_dir" 2>&1 |
    tee "$log_dir/mutant-build.log"

if grep -Ei 'warning:|error:' "$log_dir/mutant-build.log"; then
    echo "FAIL: mutant build co warning hoac error"
    exit 1
fi

# thu thap kernel log moi trong thoi gian test
echo "========== KERNEL MONITOR =========="

stdbuf -oL dmesg --follow-new --raw \
    > "$log_dir/dmesg.log" \
    2> "$log_dir/dmesg-monitor.err" &

monitor_pid=$!

sleep 0.5

if ! kill -0 "$monitor_pid" 2>/dev/null; then
    echo "FAIL: khong khoi dong duoc dmesg"
    exit 1
fi

echo "========== LIFECYCLE =========="

timeout 30s bash tests/test-lifecycle.sh 2>&1 |
    tee "$log_dir/lifecycle.log"

check_removed

echo "========== FUNCTIONAL =========="

load_module ./sbpipe.ko 127

timeout 10s ./tests/test-functional 2>&1 |
    tee "$log_dir/functional.log"

unload_module

echo "========== WAKEUP =========="

load_module ./sbpipe.ko 127

timeout 10s stdbuf -oL ./tests/test-wakeup 2>&1 |
    tee "$log_dir/wakeup.log"

unload_module

echo "========== BLOCKING =========="

load_module ./sbpipe.ko 127

timeout 20s ./tests/test-blocking 2>&1 |
    tee "$log_dir/blocking.log"

unload_module

echo "========== SIGNAL =========="

load_module ./sbpipe.ko 127

timeout 15s ./tests/test-signal 2>&1 |
    tee "$log_dir/signal.log"

unload_module

echo "========== STRESS TEST =========="

load_module ./sbpipe.ko 4096

timeout 155s ./tests/stress 120 2>&1 |
    tee "$log_dir/stress.log"

unload_module

echo "========== MUTATION TEST =========="

# kiem tra cung mot bai test tren driver co loi
load_module "$mutant_dir/sbpipe.ko" 127

if timeout 10s stdbuf -oL ./tests/test-wakeup \
    > "$log_dir/mutant.log" 2>&1; then

    mutant_status=0
else
    mutant_status=$?
fi

cat "$log_dir/mutant.log"

if (( mutant_status != 1 )); then
    echo "FAIL: mutant tra ma thoat khong dung"
    exit 1
fi

if ! grep -Fq \
    "FAIL: reader timed out while waiting for XYZ" \
    "$log_dir/mutant.log"; then

    echo "FAIL: mutant that bai sai nguyen nhan"
    exit 1
fi

unload_module

sleep 1

if ! grep -Fq \
    "mutant reader timed out with mutex held" \
    "$log_dir/dmesg.log"; then

    echo "FAIL: khong tim thay log loi dong bo cua mutant"
    exit 1
fi

echo "PASS: phat hien dung loi giu mutex cua mutant"

echo "========== CLEANUP =========="

check_removed

echo "PASS: tai nguyen da duoc giai phong"

# dung theo doi kernel log
if ! kill -0 "$monitor_pid" 2>/dev/null; then
    echo "FAIL: dmesg monitor da dung bat thuong"
    exit 1
fi

kill "$monitor_pid"
wait "$monitor_pid" 2>/dev/null || true
monitor_pid=""

echo "========== KERNEL LOG =========="

if [[ -s "$log_dir/dmesg-monitor.err" ]]; then
    cat "$log_dir/dmesg-monitor.err"
    echo "FAIL: loi trong qua trinh thu kernel log"
    exit 1
fi

if ! grep -q 'sbpipe: module loaded' "$log_dir/dmesg.log"; then
    echo "FAIL: thieu log nap module"
    exit 1
fi

if ! grep -q 'sbpipe: module unloaded' "$log_dir/dmesg.log"; then
    echo "FAIL: thieu log go module"
    exit 1
fi

# kiem tra muc do tu 0 den 4 va cac tu khoa loi
awk '
{
    bad = 0

    if (match($0, /^<[0-9]+>/)) {
        priority = substr($0, 2, RLENGTH - 2) + 0

        if (priority % 8 <= 4)
            bad = 1
    }

    line = tolower($0)

    if (line ~ /bug:|oops:|warning:|kasan:|kcsan:|kernel panic|general protection fault/)
        bad = 1

    if (bad)
        print
}
' "$log_dir/dmesg.log" > "$log_dir/kernel-errors.log"

if [[ -s "$log_dir/kernel-errors.log" ]]; then
    cat "$log_dir/kernel-errors.log"
    echo "FAIL: phat hien loi hoac canh bao kernel"
    exit 1
fi

echo "PASS: khong phat hien loi hoac canh bao kernel"

echo "========== FINAL RESULT =========="

{
    echo "PASS: build driver"
    echo "PASS: build tests"
    echo "PASS: lifecycle"
    echo "PASS: functional"
    echo "PASS: wakeup"
    echo "PASS: blocking"
    echo "PASS: signal"
    echo "PASS: stress 120 giay"
    echo "PASS: mutation testing"
    echo "PASS: cleanup"
    echo "PASS: kernel log"
    echo "ALL TESTS PASSED"
    echo "Logs: $log_dir"
} | tee "$log_dir/summary.log"
