#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define DEVICE "/dev/sbpipe0"
#define CAPACITY 127

static volatile sig_atomic_t signal_received = 0;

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

static void signal_handler(int signo)
{
    (void)signo;

    signal_received = 1;
}

static int open_device(int flags)
{
    int fd = open(DEVICE, flags);

    if (fd < 0) {
        perror("open");
        exit(EXIT_FAILURE);
    }

    return fd;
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

static void setup_signal(void)
{
    struct sigaction sa = {0};

    sa.sa_handler = signal_handler;

    sigemptyset(&sa.sa_mask);

    // khong tu dong thuc hien lai system call
    sa.sa_flags = 0;

    if (sigaction(SIGALRM, &sa, NULL) < 0) {
        perror("sigaction");
        exit(EXIT_FAILURE);
    }
}

static void test_read_interrupt(int r)
{
    unsigned char buf[8];
    ssize_t n;
    int saved_errno;

    signal_received = 0;

    // gui signal sau 1 giay khi reader dang cho
    alarm(1);

    errno = 0;

    n = read(r, buf, 1);
    saved_errno = errno;

    alarm(0);

    check(signal_received,
          "reader did not receive signal");

    check(n == -1,
          "blocking read was not interrupted");

    check(saved_errno == EINTR,
          "read should return EINTR");

    printf("PASS: signal ngat blocking read tra EINTR\n");
}

static void test_write_interrupt(int w)
{
    ssize_t n;
    int saved_errno;

    signal_received = 0;

    // gui signal khi writer dang cho fifo co cho
    alarm(1);

    errno = 0;

    n = write(w, "B", 1);
    saved_errno = errno;

    alarm(0);

    check(signal_received,
          "writer did not receive signal");

    check(n == -1,
          "blocking write was not interrupted");

    check(saved_errno == EINTR,
          "write should return EINTR");

    printf("PASS: signal ngat blocking write tra EINTR\n");
}

int main(void)
{
    int r, w;

    unsigned char buf[256];
    unsigned char data[CAPACITY];

    setvbuf(stdout, NULL, _IONBF, 0);

    check_capacity();

    setup_signal();

    r = open_device(O_RDONLY);
    w = open_device(O_WRONLY);

    // fifo rong va van con writer
    test_read_interrupt(r);

    check(write(w, "ABC", 3) == 3,
          "write after interrupted read failed");

    check(read(r, buf, 3) == 3,
          "read after interrupted read failed");

    check(memcmp(buf, "ABC", 3) == 0,
          "incorrect data after interrupted read");

    printf("PASS: doc ghi binh thuong sau khi ngat read\n");

    // ghi day fifo truoc khi kiem tra writer
    memset(data, 'A', CAPACITY);

    check(write(w, data, CAPACITY) == CAPACITY,
          "cannot fill FIFO");

    test_write_interrupt(w);

    // kiem tra du lieu cu sau khi bi ngat
    check(read(r, buf, CAPACITY) == CAPACITY,
          "incorrect FIFO length after signal");

    check(memcmp(buf, data, CAPACITY) == 0,
          "FIFO data changed after signal");

    printf("PASS: fifo bao toan du lieu sau khi ngat write\n");

    check(write(w, "XYZ", 3) == 3,
          "write after signal failed");

    check(read(r, buf, 3) == 3,
          "read after signal failed");

    check(memcmp(buf, "XYZ", 3) == 0,
          "incorrect data after signal");

    printf("PASS: driver van hoat dong sau khi nhan signal\n");

    check(close(w) == 0, "close writer failed");
    check(close(r) == 0, "close reader failed");

    printf("PASS: tat ca signal test\n");

    return EXIT_SUCCESS;
}
