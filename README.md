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

## 6. Tiến độ

- [x] Chuẩn bị môi trường phát triển
- [ ] Hoàn thành Lab 5.3
- [ ] Xây dựng sbpipe driver
- [ ] Hoàn thiện cơ chế đồng bộ
- [ ] Kiểm thử chức năng
- [ ] Stress testing
- [ ] Mutation testing
- [ ] Hoàn thiện báo cáo
