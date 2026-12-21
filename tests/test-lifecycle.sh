#!/usr/bin/env bash

set -euo pipefail

cd -- "$(dirname -- "$0")/.."

if (( EUID != 0 )); then
    echo "Can chay bang sudo"
    exit 1
fi

if [[ -d /sys/module/sbpipe ]]; then
    echo "Module dang duoc nap"
    exit 1
fi

cleanup() {
    local status=$?

    if [[ -d /sys/module/sbpipe ]]; then
        rmmod sbpipe || status=1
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

    echo "PASS: module, device nodes, class va major da duoc go"
}


# kiem tra capacity khong hop le
for cap in 0 1 63; do
    if output=$(LC_ALL=C insmod ./sbpipe.ko capacity="$cap" 2>&1); then
        echo "FAIL: capacity=$cap duoc chap nhan"
        exit 1
    fi

    if [[ "$output" != *"Invalid argument"* &&
          "$output" != *"Invalid parameters"* ]]; then
        echo "$output"
        exit 1
    fi
    echo "PASS: capacity=$cap bi tu choi"
    check_removed
done


# kiem tra capacity hop le
for cap in 64 127 4096; do
    insmod ./sbpipe.ko capacity="$cap"

    udevadm settle

    actual=$(cat /sys/module/sbpipe/parameters/capacity)

    [[ "$actual" == "$cap" ]]
    [[ -c /dev/sbpipe0 ]]
    [[ -c /dev/sbpipe1 ]]
    [[ -d /sys/class/sbpipe ]]

    grep -qw sbpipe /proc/devices

    echo "PASS: capacity=$cap va hai thiet bi duoc tao"

    rmmod sbpipe
    udevadm settle

    check_removed
done


# kiem tra gia tri mac dinh
insmod ./sbpipe.ko

actual=$(cat /sys/module/sbpipe/parameters/capacity)

[[ "$actual" == "4096" ]]

echo "PASS: capacity mac dinh bang 4096"

rmmod sbpipe
udevadm settle

check_removed
# kiem tra go module khi thiet bi dang duoc mo
insmod ./sbpipe.ko capacity=127

udevadm settle

exec 3<>/dev/sbpipe0
exec 4<>/dev/sbpipe1

echo "Dang mo hai thiet bi"

lsmod | grep '^sbpipe '

if output=$(LC_ALL=C rmmod sbpipe 2>&1); then
    echo "FAIL: go duoc module khi thiet bi dang mo"
    exit 1
fi

echo "$output"

if [[ "$output" != *"in use"* &&
      "$output" != *"busy"* ]]; then
    echo "FAIL: rmmod that bai do nguyen nhan khac"
    exit 1
fi

[[ -d /sys/module/sbpipe ]]

echo "PASS: khong the go module khi hai thiet bi dang mo"

# dong thiet bi thu nhat
exec 3>&-

if output=$(LC_ALL=C rmmod sbpipe 2>&1); then
    echo "FAIL: go duoc module khi van con thiet bi dang mo"
    exit 1
fi

echo "$output"

if [[ "$output" != *"in use"* &&
      "$output" != *"busy"* ]]; then
    echo "FAIL: rmmod that bai do nguyen nhan khac"
    exit 1
fi

[[ -d /sys/module/sbpipe ]]

echo "PASS: khong the go module khi con mot thiet bi dang mo"

# dong thiet bi cuoi cung
exec 4>&-

rmmod sbpipe

udevadm settle

check_removed

echo "PASS: go module thanh cong sau khi dong het thiet bi"

echo "PASS: tat ca lifecycle test"
