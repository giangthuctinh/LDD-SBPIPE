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
#define CAPACITY 127

struct job {
    int fd;
    int is_write;
    unsigned char data[128];
    size_t size;
    ssize_t result;
    int error;
    atomic_bool started;
    atomic_bool finished;
    pthread_t thread;
};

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

static void check_thread(int error, const char *operation)
{
    if (error != 0) {
        errno = error;
        perror(operation);
        exit(EXIT_FAILURE);
    }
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

static void *worker(void *arg)
{
    struct job *job = arg;

    atomic_store(&job->started, true);

    if (job->is_write)
        job->result = write(job->fd, job->data, job->size);
    else
        job->result = read(job->fd, job->data, job->size);

    if (job->result < 0)
        job->error = errno;

    atomic_store(&job->finished, true);

    return NULL;
}

static void start_job(struct job *job)
{
    atomic_init(&job->started, false);
    atomic_init(&job->finished, false);

    job->result = -1;
    job->error = 0;

    check_thread(
        pthread_create(&job->thread, NULL, worker, job),
        "pthread_create"
    );

    // cho luong bat dau thao tac doc hoac ghi
    for (int i = 0; i < 2000; i++) {
        if (atomic_load(&job->started))
            break;

        usleep(1000);
    }

    check(atomic_load(&job->started),
          "worker did not start");

    usleep(200000);

    check(!atomic_load(&job->finished),
          "operation returned before wakeup");
}

static void finish_job(struct job *job, ssize_t expected)
{
    struct timespec deadline;
    int ret;

    if (clock_gettime(CLOCK_REALTIME, &deadline) < 0) {
        perror("clock_gettime");
        exit(EXIT_FAILURE);
    }

    deadline.tv_sec += 3;

    ret = pthread_timedjoin_np(job->thread, NULL, &deadline);

    if (ret == ETIMEDOUT)
        fail("worker timed out");

    check_thread(ret, "pthread_timedjoin_np");

    if (job->result < 0) {
        errno = job->error;
        perror("worker");
        exit(EXIT_FAILURE);
    }

    check(job->result == expected,
          "unexpected number of bytes");
}

int main(void)
{
    int r, w, nb;
    int w1, w2;
    ssize_t n;

    unsigned char buf[256];
    unsigned char data[256];
    unsigned char expected[256];

    struct job job = {0};

    setvbuf(stdout, NULL, _IONBF, 0);

    check_capacity();

    r = open_device(O_RDONLY);
    w = open_device(O_WRONLY);
    nb = open_device(O_WRONLY | O_NONBLOCK);

    // kiem tra yeu cau doc ghi 0 byte
    check(read(r, buf, 0) == 0,
          "zero length read failed");

    check(write(w, "", 0) == 0,
          "zero length write failed");

    printf("PASS: doc va ghi 0 byte\n");

    // ghi day fifo
    memset(data, 'A', CAPACITY);

    check(write(w, data, CAPACITY) == CAPACITY,
          "cannot fill FIFO");

    errno = 0;
    n = write(nb, "B", 1);

    check(n == -1 && errno == EAGAIN,
          "full FIFO should return EAGAIN");

    printf("PASS: fifo day tra EAGAIN khi ghi nonblocking\n");

    // writer phai cho khi fifo day
    job.fd = w;
    job.is_write = 1;
    job.size = 1;
    job.data[0] = 'B';

    start_job(&job);

    check(read(r, buf, 1) == 1 && buf[0] == 'A',
          "cannot release one byte");

    finish_job(&job, 1);

    memset(expected, 'A', 126);
    expected[126] = 'B';

    check(read(r, buf, CAPACITY) == CAPACITY,
          "incorrect FIFO length");

    check(memcmp(buf, expected, CAPACITY) == 0,
          "incorrect FIFO data");

    printf("PASS: reader danh thuc writer khi fifo co cho\n");

    // fifo con trong 63 byte
    memset(data, 'C', 64);

    check(write(w, data, 64) == 64,
          "initial atomic write failed");

    memset(data, 'D', 64);

    errno = 0;
    n = write(nb, data, 64);

    check(n == -1 && errno == EAGAIN,
          "atomic write should return EAGAIN");

    printf("PASS: ghi 64 byte khi con 63 byte tra EAGAIN\n");

    // writer cho den khi du 64 byte trong
    job.fd = w;
    job.is_write = 1;
    job.size = 64;

    memset(job.data, 'D', 64);

    start_job(&job);

    check(read(r, buf, 1) == 1 && buf[0] == 'C',
          "cannot release space for atomic write");

    finish_job(&job, 64);

    memset(expected, 'C', 63);
    memset(expected + 63, 'D', 64);

    check(read(r, buf, CAPACITY) == CAPACITY,
          "atomic write length mismatch");

    check(memcmp(buf, expected, CAPACITY) == 0,
          "atomic write data mismatch");

    printf("PASS: ghi nguyen tu khi du 64 byte trong\n");

    check(close(nb) == 0, "close nonblocking writer");
    check(close(w) == 0, "close writer");
    check(close(r) == 0, "close reader");

    // kiem tra eof khi co hai writer
    r = open_device(O_RDONLY);
    w1 = open_device(O_WRONLY);
    w2 = open_device(O_WRONLY);

    job.fd = r;
    job.is_write = 0;
    job.size = 1;

    start_job(&job);

    check(close(w1) == 0, "close first writer");

    usleep(200000);

    check(!atomic_load(&job.finished),
          "reader received premature EOF");

    printf("PASS: dong mot writer chua tra EOF\n");

    // writer cuoi dong thi reader phai nhan eof
    check(close(w2) == 0, "close last writer");

    finish_job(&job, 0);

    printf("PASS: writer cuoi dong danh thuc reader va tra EOF\n");

    check(close(r) == 0, "close reader");

    printf("PASS: tat ca blocking test\n");

    return EXIT_SUCCESS;
}
