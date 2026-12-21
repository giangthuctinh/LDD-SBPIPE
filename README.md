# SBPIPE - Linux Character Device Driver

## 1. Giới thiệu

SBPIPE là character device driver được phát triển từ
simplebuf Lab 5.3, hỗ trợ nhiều tiến trình đọc và ghi
đồng thời theo mô hình MPMC.

Driver cung cấp hai thiết bị FIFO độc lập:

- `/dev/sbpipe0`
- `/dev/sbpipe1`

Mỗi thiết bị có bộ đệm vòng, mutex và hai wait queue riêng.

## 2. Môi trường

- Ubuntu trên VMware Workstation
- Linux kernel 7.0.0-48-generic
- Kiến trúc x86-64
- CPU 4 vCPU
- RAM 4 GB
- GCC 15.2.0
- GNU Make 4.4.1


## 3. Biên dịch driver

```bash
make clean
make
```

Sau khi biên dịch thành công, file `sbpipe.ko` được tạo ra.

Kiểm tra thông tin module:

```bash
modinfo ./sbpipe.ko
```

## 4. Nạp và gỡ module

### 4.1. Nạp module

```bash
sudo insmod ./sbpipe.ko capacity=4096
```

Tham số `capacity` quy định dung lượng FIFO của mỗi thiết bị.

- Giá trị mặc định là 4096 byte.
- Giá trị tối thiểu là 64 byte.

### 4.2. Kiểm tra thiết bị

```bash
lsmod | grep sbpipe
ls -l /dev/sbpipe*
ls /sys/class/sbpipe/
cat /sys/module/sbpipe/parameters/capacity
grep sbpipe /proc/devices
```

### 4.3. Kiểm tra đọc ghi cơ bản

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

### 4.4. Gỡ module

```bash
sudo rmmod sbpipe
```

## 5. Chạy bộ kiểm thử tự động

Đảm bảo module sbpipe chưa được nạp trước khi chạy.

```bash
sudo bash ./run_tests.sh
```

Script tự động biên dịch driver, biên dịch các chương trình
kiểm thử, nạp, gỡ module, thực hiện mutation testing
và kiểm tra kernel log.

| File | Nội dung kiểm thử |
|---|---|
| `tests/test-lifecycle.sh` | Capacity, nạp và gỡ module, module đang sử dụng |
| `tests/test-functional.c` | FIFO, hai thiết bị độc lập, ESPIPE, EAGAIN, EFAULT, poll và EOF |
| `tests/test-wakeup.c` | Đánh thức reader đang chờ |
| `tests/test-blocking.c` | Blocking I/O, atomic write và nhiều writer |
| `tests/test-signal.c` | Ngắt blocking read/write bằng signal |
| `tests/stress.c` | Kiểm thử đồng thời 4 writer và 4 reader |
| `mutant/hold-mutex.patch` | Tạo lỗi đồng bộ phục vụ mutation testing |

### 5.1. Stress testing

Stress test chạy trong 120 giây với 4 writer và 4 reader.

Mỗi bản ghi có kích thước 64 byte, gồm writer ID,
sequence number và payload.

Chương trình kiểm tra dữ liệu bị mất, trùng lặp
hoặc sai nội dung.

### 5.2. Mutation testing

Script tạo phiên bản driver có lỗi trong thư mục tạm
bằng cách `mutant/hold-mutex.patch`.

Phiên bản mutant cố tình giữ mutex khi reader ngủ
chờ dữ liệu khiến writer không thể ghi dữ liệu
trong thời gian chờ.

Kết quả mong đợi trên driver chính:

```text
PASS: reader received XYZ
```

Kết quả mong đợi trên phiên bản mutant:

```text
FAIL: reader timed out while waiting for XYZ
```

Script xác nhận nguyên nhân thất bại thông qua mã thoát,
thông báo kiểm thử, kernel log.

### 5.3. Kết quả kiểm thử

Khi toàn bộ kiểm thử thành công script hiển thị:

```text
ALL TESTS PASSED
```

Kiểm tra mã thoát ngay sau khi chạy script:

```bash
echo $?
```

- `0` - Tất cả kiểm thử thành công.
- Khác `0` - Có lỗi trong quá trình thực hiện.

Mỗi lần chạy tạo một thư mục log riêng trong `logs/run-*`,
bao gồm kết quả biên dịch, kết quả từng bài kiểm thử,
mutation testing và dmesg.

## 6. Dọn dẹp

Gỡ module nếu đang được nạp:

```bash
sudo rmmod sbpipe
```

Xóa các file sinh ra khi biên dịch kernel module:

```bash
make clean
```
