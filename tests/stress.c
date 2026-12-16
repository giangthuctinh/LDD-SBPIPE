#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define DEVICE "/dev/sbpipe0"
#define NWRITERS 4
#define NREADERS 4
#define RECORD_SIZE 64
#define MAX_SEQ (UINT32_C(1) << 27)

struct record {
    uint32_t writer;
    uint32_t seq;
    unsigned char payload[56];
};

_Static_assert(sizeof(struct record) == RECORD_SIZE,
               "record must be exactly 64 bytes");

struct bitmap {
    unsigned char *data;
    size_t bytes;
};

struct worker {
    int fd;
    unsigned int id;
    uint32_t count;
    struct bitmap seen[NWRITERS];
};

static struct worker writers[NWRITERS];
static struct worker readers[NREADERS];
static pthread_barrier_t start;
static atomic_bool stop_writers;

static void fail(const char *message)
{
    fprintf(stderr, "FAIL: %s\n", message);
    exit(EXIT_FAILURE);
}

static void check_thread(int error, const char *operation)
{
    if (error) {
        errno = error;
        perror(operation);
        exit(EXIT_FAILURE);
    }
}

static void wait_for_start(void)
{
    int result = pthread_barrier_wait(&start);

    if (result != PTHREAD_BARRIER_SERIAL_THREAD)
        check_thread(result, "pthread_barrier_wait");
}

static void make_record(struct record *rec, uint32_t writer, uint32_t seq)
{
    uint32_t value = seq * UINT32_C(747796405) +
                     writer * UINT32_C(2891336453) + 1;

    rec->writer = writer;
    rec->seq = seq;

    for (size_t i = 0; i < sizeof(rec->payload); i++) {
        value ^= value << 13;
        value ^= value >> 17;
        value ^= value << 5;
        rec->payload[i] = (unsigned char)value;
    }
}

static void mark_seen(struct bitmap *map, uint32_t seq)
{
    size_t index = seq / 8;
    unsigned char bit = (unsigned char)(1U << (seq % 8));

    if (index >= map->bytes) {
        size_t bytes = map->bytes ? map->bytes : 128;
        unsigned char *grown;

        while (index >= bytes)
            bytes *= 2;

        grown = realloc(map->data, bytes);
        if (!grown)
            fail("bitmap allocation failed");

        memset(grown + map->bytes, 0, bytes - map->bytes);
        map->data = grown;
        map->bytes = bytes;
    }

    if (map->data[index] & bit)
        fail("duplicate record in one reader");

    map->data[index] |= bit;
}

static void *writer_thread(void *arg)
{
    struct worker *worker = arg;

    wait_for_start();

    while (!atomic_load(&stop_writers)) {
        struct record rec;
        ssize_t n;

        if (worker->count == MAX_SEQ)
            fail("writer reached sequence limit before timeout");

        make_record(&rec, worker->id, worker->count);

        // moi ban ghi phai duoc ghi tron trong mot lan write
        do {
            n = write(worker->fd, &rec, sizeof(rec));
        } while (n < 0 && errno == EINTR);

        if (n != (ssize_t)sizeof(rec))
            fail("write did not return 64 bytes");

        worker->count++;
    }

    if (close(worker->fd) < 0)
        fail("close writer failed");

    return NULL;
}

static void *reader_thread(void *arg)
{
    struct worker *worker = arg;

    wait_for_start();

    for (;;) {
        struct record rec;
        struct record expected;
        ssize_t n;

        do {
            n = read(worker->fd, &rec, sizeof(rec));
        } while (n < 0 && errno == EINTR);

        if (n == 0)
            break;
        if (n != (ssize_t)sizeof(rec))
            fail("read did not return 64 bytes");
        if (rec.writer >= NWRITERS || rec.seq >= MAX_SEQ)
            fail("invalid record ID or sequence");

        make_record(&expected, rec.writer, rec.seq);
        if (memcmp(rec.payload, expected.payload, sizeof(rec.payload)) != 0)
            fail("record payload is corrupt");

        mark_seen(&worker->seen[rec.writer], rec.seq);
    }

    if (close(worker->fd) < 0)
        fail("close reader failed");

    return NULL;
}

static void verify_records(void)
{
    uint64_t total = 0;

    for (unsigned int w = 0; w < NWRITERS; w++) {
        uint32_t count = writers[w].count;
        size_t bytes = (count + 7U) / 8U;

        if (!count)
            fail("a writer produced no records");

        for (unsigned int r = 0; r < NREADERS; r++) {
            struct bitmap *map = &readers[r].seen[w];

            for (size_t i = bytes; i < map->bytes; i++) {
                if (map->data[i])
                    fail("received sequence outside the written range");
            }
        }

        for (size_t i = 0; i < bytes; i++) {
            unsigned int merged = 0;
            unsigned int expected = 255;

            // doc bitmap sau khi tat ca luong reader da ket thuc
            for (unsigned int r = 0; r < NREADERS; r++) {
                struct bitmap *map = &readers[r].seen[w];
                unsigned int bits = i < map->bytes ? map->data[i] : 0;

                if (merged & bits)
                    fail("duplicate record across readers");

                merged |= bits;
            }

            if (i + 1 == bytes && count % 8)
                expected = (1U << (count % 8)) - 1U;

            if (merged != expected)
                fail("missing or unexpected sequence");
        }

        printf("writer %u: %u records\n", w, count);
        total += count;
    }

    printf("PASS: %llu records, missing=0 duplicates=0 corrupt=0\n",
           (unsigned long long)total);
}

int main(int argc, char **argv)
{
    pthread_t writer_threads[NWRITERS];
    pthread_t reader_threads[NREADERS];
    struct timespec remaining = { .tv_sec = 120, .tv_nsec = 0 };

    if (argc == 2 && strcmp(argv[1], "5") == 0) {
        remaining.tv_sec = 5;
    } else if (argc != 1 && !(argc == 2 && strcmp(argv[1], "120") == 0)) {
        fprintf(stderr, "Usage: %s [5|120]\n", argv[0]);
        return EXIT_FAILURE;
    }

    check_thread(pthread_barrier_init(&start, NULL, NWRITERS + NREADERS + 1),
                 "pthread_barrier_init");

    // mo tat ca dau ghi truoc khi reader bat dau doc
    for (unsigned int i = 0; i < NWRITERS; i++) {
        writers[i].id = i;
        writers[i].fd = open(DEVICE, O_WRONLY);
        if (writers[i].fd < 0) {
            perror("open writer");
            return EXIT_FAILURE;
        }
    }

    for (unsigned int i = 0; i < NREADERS; i++) {
        readers[i].fd = open(DEVICE, O_RDONLY);
        if (readers[i].fd < 0) {
            perror("open reader");
            return EXIT_FAILURE;
        }
    }

    for (unsigned int i = 0; i < NWRITERS; i++)
        check_thread(pthread_create(&writer_threads[i], NULL, writer_thread,
                                    &writers[i]), "pthread_create writer");

    for (unsigned int i = 0; i < NREADERS; i++)
        check_thread(pthread_create(&reader_threads[i], NULL, reader_thread,
                                    &readers[i]), "pthread_create reader");

    printf("Running %u writers and %u readers for %ld seconds\n",
           NWRITERS, NREADERS, (long)remaining.tv_sec);
    fflush(stdout);

    wait_for_start();

    while (nanosleep(&remaining, &remaining) < 0) {
        if (errno != EINTR)
            fail("nanosleep failed");
    }

    atomic_store(&stop_writers, true);

    for (unsigned int i = 0; i < NWRITERS; i++)
        check_thread(pthread_join(writer_threads[i], NULL), "join writer");

    // sau khi writer dong, reader doc not fifo roi nhan eof
    for (unsigned int i = 0; i < NREADERS; i++)
        check_thread(pthread_join(reader_threads[i], NULL), "join reader");

    verify_records();

    for (unsigned int r = 0; r < NREADERS; r++)
        for (unsigned int w = 0; w < NWRITERS; w++)
            free(readers[r].seen[w].data);

    pthread_barrier_destroy(&start);
    return EXIT_SUCCESS;
}
