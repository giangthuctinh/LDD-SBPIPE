#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#define DEVICE0 "/dev/sbpipe0"
#define DEVICE1 "/dev/sbpipe1"
#define CAPACITY 127

static void fail(const char *message)
{
    fprintf(stderr, "FAIL: %s\n", message);
    exit(EXIT_FAILURE);
}

static void check(int condition, const char *message)
{
    if (!condition)
        fail(message);
}

static int open_device(const char *path, int flags)
{
    int fd = open(path, flags | O_NONBLOCK);

    if (fd < 0) {
        perror(path);
        exit(EXIT_FAILURE);
    }

    return fd;
}

static short get_events(int fd, short events)
{
    struct pollfd pfd = {
        .fd = fd,
        .events = events,
        .revents = 0
    };

    int ret = poll(&pfd, 1, 0);

    if (ret < 0) {
        perror("poll");
        exit(EXIT_FAILURE);
    }

    check(!(pfd.revents & (POLLERR | POLLNVAL)),
          "unexpected poll error");

    return pfd.revents;
}

static void check_capacity(void)
{
    FILE *file;
    unsigned int capacity;

    file = fopen("/sys/module/sbpipe/parameters/capacity", "r");

    if (!file) {
        perror("capacity");
        exit(EXIT_FAILURE);
    }

    check(fscanf(file, "%u", &capacity) == 1,
          "cannot read capacity");

    fclose(file);

    check(capacity == CAPACITY, "load with capacity=127");
}

int main(void)
{
    int r, w, other;
    ssize_t n;
    short mask;

    unsigned char buf[256];
    unsigned char data[256];
    unsigned char expected[256];

    setvbuf(stdout, NULL, _IONBF, 0);

    check_capacity();

    r = open_device(DEVICE0, O_RDONLY);
    w = open_device(DEVICE0, O_WRONLY);
    other = open_device(DEVICE1, O_RDWR);

    // thiet bi stream khong ho tro thay doi offset
    errno = 0;

    check(lseek(r, 0, SEEK_SET) == -1 &&
          errno == ESPIPE,
          "lseek should return ESPIPE");

    printf("PASS: lseek tra ESPIPE\n");

    // fifo rong nhung van con writer
    errno = 0;

    n = read(r, buf, 1);

    check(n == -1 && errno == EAGAIN,
          "empty FIFO should return EAGAIN");

    check(get_events(r, POLLIN) == 0,
          "empty FIFO should not have POLLIN");

    check(get_events(w, POLLOUT) & POLLOUT,
          "empty FIFO should have POLLOUT");

    printf("PASS: fifo rong va nonblocking read\n");

    // dua chi so doc ghi ve gan cuoi bo dem
    memset(data, 'A', 100);

    check(write(w, data, 100) == 100,
          "initial write failed");

    check(read(r, buf, CAPACITY) == 100,
          "initial read failed");

    check(memcmp(buf, data, 100) == 0,
          "initial data mismatch");

    // ghi qua ranh gioi cuoi bo dem
    for (int i = 0; i < 64; i++)
        data[i] = (unsigned char)i;

    check(write(w, data, 64) == 64,
          "wraparound write failed");

    check(get_events(r, POLLIN) & POLLIN,
          "missing POLLIN");

    check(write(other, "RIGHT", 5) == 5,
          "device 1 write failed");

    check(read(other, buf, CAPACITY) == 5,
          "device 1 read failed");

    check(memcmp(buf, "RIGHT", 5) == 0,
          "device 1 data mismatch");

    check(read(r, buf, CAPACITY) == 64,
          "wraparound read failed");

    check(memcmp(buf, data, 64) == 0,
          "wraparound data mismatch");

    printf("PASS: fifo quay vong va hai thiet bi doc lap\n");

    // ghi 97 byte de fifo con trong 30 byte
    memset(data, 'B', 97);

    check(write(w, data, 97) == 97,
          "write 97 bytes failed");

    memset(data, 'C', 64);

    errno = 0;
    n = write(w, data, 64);

    check(n == -1 && errno == EAGAIN,
          "atomic write should return EAGAIN");

    check(get_events(w, POLLOUT) & POLLOUT,
          "missing POLLOUT with free space");

    printf("PASS: atomic write va EAGAIN\n");

    // lenh ghi lon hon 64 byte co the ghi mot phan
    memset(data, 'D', 65);

    check(write(w, data, 65) == 30,
          "partial write should return 30");

    check(get_events(w, POLLOUT) == 0,
          "full FIFO should not have POLLOUT");

    printf("PASS: partial write va fifo day\n");

    check(read(r, buf, 1) == 1 && buf[0] == 'B',
          "single byte read failed");

    check(get_events(w, POLLOUT) & POLLOUT,
          "POLLOUT not restored");

    memset(expected, 'B', 96);
    memset(expected + 96, 'D', 30);

    check(read(r, buf, CAPACITY) == 126,
          "incorrect remaining data length");

    check(memcmp(buf, expected, 126) == 0,
          "FIFO data order mismatch");

    printf("PASS: POLLOUT va thu tu du lieu FIFO\n");

    // kiem tra con tro user khong hop le
    check(write(w, "ABC", 3) == 3,
          "write ABC failed");

    errno = 0;

    n = syscall(SYS_write, w, (void *)NULL, (size_t)3);

    check(n == -1 && errno == EFAULT,
          "invalid write should return EFAULT");

    errno = 0;

    n = syscall(SYS_read, r, (void *)NULL, (size_t)3);

    check(n == -1 && errno == EFAULT,
          "invalid read should return EFAULT");

    printf("PASS: doc va ghi con tro NULL tra EFAULT\n");

    check(write(w, "DEF", 3) == 3,
          "write DEF failed");

    check(get_events(r, POLLIN) & POLLIN,
          "missing POLLIN after write");

    // dong writer cuoi khi fifo van con du lieu
    check(close(w) == 0, "close writer failed");

    mask = get_events(r, POLLIN);

    check((mask & POLLIN) && (mask & POLLHUP),
          "expected POLLIN and POLLHUP");

    printf("PASS: POLLIN va POLLHUP dong thoi\n");

    check(read(r, buf, CAPACITY) == 6,
          "incorrect data length after EFAULT");

    check(memcmp(buf, "ABCDEF", 6) == 0,
          "FIFO changed after EFAULT");

    printf("PASS: bao toan du lieu sau EFAULT\n");

    mask = get_events(r, POLLIN);

    check((mask & POLLHUP) && !(mask & POLLIN),
          "expected POLLHUP without POLLIN");

    check(read(r, buf, 1) == 0,
          "expected EOF");

    printf("PASS: doc het du lieu va nhan EOF\n");

    check(close(r) == 0, "close reader failed");
    check(close(other) == 0, "close device 1 failed");

    printf("PASS: tat ca functional test\n");

    return EXIT_SUCCESS;
}

