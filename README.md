# SBPIPE

Bài tập lớn môn Lập trình điều khiển thiết bị.

Driver SBPIPE được phát triển từ simplebuf, tạo hai thiết bị ký tự
/dev/sbpipe0 và /dev/sbpipe1 hoạt động theo cơ chế FIFO, hỗ trợ
nhiều tiến trình đọc và ghi đồng thời.

## 1. Môi trường kiểm thử

- Ubuntu 26.04.1 LTS trên VMware
- Kernel 7.0.0-48-generic
- Kiến trúc x86-64
- 4 CPU ảo
- GCC 15.2.0
- GNU Make 4.4.1

## 2. Cài đặt công cụ cần thiết

```bash
sudo apt update
sudo apt install git build-essential linux-headers-$(uname -r) patch
```

## 3. Tải mã nguồn

```bash
git clone https://github.com/giangthuctinh/LDD-SBPIPE.git
cd LDD-SBPIPE
```

## 4. Biên dịch và nạp module

```bash
make clean
make
sudo insmod ./sbpipe.ko capacity=127
sudo udevadm settle
ls -l /dev/sbpipe*
```

Tham số capacity quy định dung lượng bộ đệm của mỗi thiết bị.
Giá trị mặc định là 4096 byte, tối thiểu 64 byte.

## 5. Kiểm tra đọc ghi thủ công

```bash
printf "HELLO" | sudo tee /dev/sbpipe0 > /dev/null
sudo cat /dev/sbpipe0
echo
```

Kết quả mong đợi là HELLO.

Gỡ module sau khi kiểm tra:

```bash
sudo rmmod sbpipe
```

## 6. Chạy toàn bộ kiểm thử tự động

Đảm bảo module chưa được nạp trước khi chạy.

```bash
sudo bash ./run_tests.sh
echo $?
```

Script tự động biên dịch, nạp module, chạy bộ kiểm thử,
kiểm tra dmesg và thu hồi tài nguyên.

Stress test sử dụng 4 luồng ghi và 4 luồng đọc trong 120 giây.

Khi tất cả kiểm thử đạt, chương trình hiển thị:

```text
ALL TESTS PASSED
```

Mã thoát bằng 0. Nhật ký kiểm thử được lưu trong thư mục logs/.

Lưu ý: Dòng FAIL trong MUTATION TEST là kết quả dự kiến khi
kiểm thử phiên bản driver cố ý gây lỗi giữ mutex.
