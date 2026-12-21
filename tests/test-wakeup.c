#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define DEVICE "/dev/sbpipe0"

static int reader_fd;
static atomic_bool started;
static atomic_bool finished;

static char buffer[4];
static ssize_t read_result;
static int read_error;

static void fail(const char *message)
{
    fprintf(stderr, "FAIL: %s\n", message);
    exit(EXIT_FAILURE);
}

static void check_thread(int error, const char *operation)
{
    if (error != 0) {
        errno = error;
        perror(operation);
        exit(EXIT_FAILURE);
    }
}

static void *reader_thread(void *arg)
{
    (void)arg;

    // bao cho luong chinh biet reader da bat dau
    atomic_store(&started, true);

    read_result = read(reader_fd, buffer, 3);

    if (read_result < 0)
        read_error = errno;

    atomic_store(&finished, true);

    return NULL;
}

int main(void)
{
    int writer_fd;
    int ret;
    pthread_t thread;
    struct timespec deadline;

    // mo writer truoc de reader khong nhan eof
    writer_fd = open(DEVICE, O_WRONLY);

    if (writer_fd < 0) {
        perror("open writer");
        return EXIT_FAILURE;
    }

    reader_fd = open(DEVICE, O_RDONLY);

    if (reader_fd < 0) {
        perror("open reader");
        close(writer_fd);
        return EXIT_FAILURE;
    }

    check_thread(
        pthread_create(&thread, NULL, reader_thread, NULL),
        "pthread_create"
    );

    // cho reader bat dau thuc hien lenh read
    for (int i = 0; i < 2000; i++) {
        if (atomic_load(&started))
            break;

        usleep(1000);
    }

    if (!atomic_load(&started))
        fail("reader did not start");

    usleep(200000);

    if (atomic_load(&finished))
        fail("reader returned before writer sent data");

    printf("PASS: reader blocked on empty FIFO\n");

    // ghi du lieu de danh thuc reader
    if (write(writer_fd, "XYZ", 3) != 3)
        fail("writer could not write XYZ");

    if (clock_gettime(CLOCK_REALTIME, &deadline) < 0) {
        perror("clock_gettime");
        return EXIT_FAILURE;
    }

    deadline.tv_sec += 3;

    ret = pthread_timedjoin_np(thread, NULL, &deadline);

    if (ret == ETIMEDOUT)
        fail("reader is still blocked");

    check_thread(ret, "pthread_timedjoin_np");

    close(writer_fd);
    close(reader_fd);

    // kiem tra loi cua phien ban mutant
    if (read_result < 0 && read_error == ETIMEDOUT)
        fail("reader timed out while waiting for XYZ");

    if (read_result < 0) {
        errno = read_error;
        perror("read");
        return EXIT_FAILURE;
    }

    if (read_result != 3)
        fail("incorrect number of bytes");

    if (memcmp(buffer, "XYZ", 3) != 0)
        fail("incorrect data");

    printf("PASS: reader received XYZ\n");

    return EXIT_SUCCESS;
}
