##1. Biên dịch driver

Chạy tại thư mục gốc của repository.

```bash
make clean
make
```

Sau khi biên dịch thành công, file `sbpipe.ko` được tạo ra.

##2. Nạp và gỡ module

### Nạp module

```bash
sudo insmod ./sbpipe.ko capacity=4096
```

'capacity`la  dung lượng FIFO của mỗi thiết bị,  mặc định là 4096 byte, tối thiểu 64 byte.

### Kiểm tra thiết bị

```bash
lsmod | grep sbpipe
ls -l /dev/sbpipe*
cat /sys/module/sbpipe/parameters/capacity
```

### Kiểm tra đọc ghi

```bash
printf 'HELLO' | sudo tee /dev/sbpipe0 > /dev/null
printf 'WORLD' | sudo tee /dev/sbpipe1 > /dev/null

sudo cat /dev/sbpipe0
echo
sudo cat /dev/sbpipe1
echo
```

Kết quả mong đợi:

```text
HELLO
WORLD
```

### Gỡ module

```bash
sudo rmmod sbpipe
```

##3. Chạy kiểm thử tự động

Đảm bảo module sbpipe chưa được nạp trước khi chạy.

```bash
sudo bash ./run_tests.sh
```

Script tự động biên dịch driver và chương trình kiểm thử,
nạp module, chạy các bài test, gỡ module, kiểm tra kernel log.

| Nhóm kiểm thử | Nội dung |
|---|---|
| Lifecycle | Kiểm tra capacity, nạp và gỡ module |
| Wakeup | Đánh thức reader đang chờ |
| Functional | FIFO, poll, EFAULT, EOF, ESPIPE |
| Blocking | Blocking I/O và atomic write |
| Signal | Ngắt thao tác đọc ghi bằng signal |
| Stress | 4 writer và 4 reader trong 120 giây |
| Cleanup | Kiểm tra giải phóng tài nguyên |
| Kernel log | Kiểm tra BUG, Oops và WARNING |

Stress test sử dụng bản ghi 64 byte để kiểm tra dữ liệu
bị mất, trùng lặp, sai nội dung.

Khi tất cả bài kiểm thử thành công, script trả về mã thoát
0 và hiển thị:

```text
ALL TESTS PASSED
```

Kết quả từng lần chạy được lưu trong thư mục `logs/run-*`.

## 6. Mutation testing

File `mutant/hold-mutex.patch` tạo lỗi cố ý giữ mutex
khi reader ngủ chờ dữ liệu.

### Kiểm tra driver chính

```bash
make
sudo insmod ./sbpipe.ko capacity=127
sudo timeout 10s python3 tests/test-wakeup.py
sudo rmmod sbpipe
```

Kết quả mong đợi:

```text
PASS: reader received XYZ
```

### Kiểm tra driver có lỗi

Tạo thư mục làm việc riêng để giữ nguyên mã nguồn chính.
Thư mục `../sbpipe-mutant-demo` phải chưa tồn tại.

```bash
git worktree add --detach ../sbpipe-mutant-demo HEAD
cd ../sbpipe-mutant-demo

git apply mutant/hold-mutex.patch
make clean
make

sudo insmod ./sbpipe.ko capacity=127
sudo timeout 10s python3 tests/test-wakeup.py
sudo dmesg | grep sbpipe | tail -10
sudo rmmod sbpipe

cd -
```

Kết quả mong đợi:

```text
FAIL: reader timed out while waiting for XYZ
```

Kết quả FAIL trên phiên bản mutant cho thấy bộ kiểm thử
phát hiện được lỗi đồng bộ đã đưa vào driver.
