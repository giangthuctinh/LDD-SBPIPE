# SBPIPE - Linux Character Device Driver

## 1. Thông tin bai tap lon

- Môn học: Lập trình điều khiển thiết bị
- Trường: Đại học Công nghệ - ĐHQGHN
- Sinh viên: Truong Hoang Giang
- MSSV:

## 2. Mục tiêu

Phát triển character device driver simplebuf thành sbpipe,
hỗ trợ nhiều tiến trình đọc và ghi dữ liệu đồng thời.

## 3. Môi trường phát triển

- Operating System: Ubuntu
- Virtual Machine: VMware Workstation
- Architecture: x86-64
- Linux Kernel: 7.0.0-48-generic
- CPU: 4 vCPU
- RAM: 4 GB
- GCC: 15.2.0
- GNU Make: 4.4.1
- Build System: Kbuild

## 4. Kiến trúc dự kiến

- MPMC Producer-Consumer
- Circular FIFO Ring Buffer
- Per-device Mutex
- Dual Wait Queues
- Atomic Write
- Non-blocking I/O
- Poll support

## 5. Cấu trúc dự án

- original/ : Lab 5.3 simplebuf
- tests/    : Functional and stress tests
- mutant/   : Mutation testing
- docs/     : Project documentation


## 6. Chạy bộ kiểm thử

Cần GCC, Make, Python 3 và kernel headers khớp với `uname -r`.
Chạy từ thư mục gốc của repository trên Ubuntu VMware.

```bash
sudo bash ./run_tests.sh
```

- Wakeup kiểm tra reader đang chờ có nhận được `XYZ` khi writer ghi.
- Functional kiểm tra FIFO quay vòng, hai thiết bị độc lập, `ESPIPE`,
  `O_NONBLOCK`, `poll()`, `EFAULT` và EOF.
- Stress chạy 4 writer và 4 reader trong 120 giây, kiểm tra bản ghi
  bị mất, trùng hoặc sai nội dung.

Mỗi lượt chạy lưu log build và kết quả test vào một thư mục `logs/run-*`.
Mutation test chạy riêng trên bản thử và lưu log đối chứng riêng.
