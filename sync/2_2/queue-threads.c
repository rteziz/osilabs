#define _GNU_SOURCE
#include "queue.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sched.h>
#include <unistd.h>
#include <time.h>
#include <sys/resource.h>

static queue_t queue;
static atomic_int stop_requested;
static int reader_cpu;
static int writer_cpu;
static int sleep_every;
static unsigned long long sequence_errors;

static void set_cpu(int cpu) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    check(pthread_setaffinity_np(pthread_self(), sizeof(set), &set));
}

static void *writer(void *unused) {
    (void)unused;
    set_cpu(writer_cpu);
    uint64_t value = 0;
    while (!atomic_load(&stop_requested)) {
        if (!queue_add(&queue, value)) {
            continue;
        }
        value++;
        if (sleep_every && value % sleep_every == 0) {
            usleep(1);
        }
    }
    queue_close(&queue);
    return NULL;
}

static void *reader(void *unused) {
    (void)unused;
    set_cpu(reader_cpu);
    uint64_t expected = 0;
    uint64_t value;
    for (;;) {
        int result = queue_get(&queue, &value);
        if (result < 0) {
            break;
        }
        if (!result) {
            continue;
        }
        if (value != expected) {
            sequence_errors++;
        }
        expected++;
    }
    return NULL;
}

static int parse_number(const char *text, int min, int max) {
    char *end;
    errno = 0;
    long value = strtol(text, &end, 10);
    if (errno || end == text || *end || value < min || value > max) {
        fprintf(stderr, "Invalid number: %s\n", text);
        exit(1);
    }
    return (int)value;
}

static double timeval_seconds(struct timeval time_value) {
    return time_value.tv_sec + time_value.tv_usec / 1e6;
}

int main(int argc, char **argv) {
    const char *modes[] = {"spin", "mutex", "cond", "sem"};
    if (argc != 8) {
        fprintf(stderr,
                "Usage: %s spin|mutex|cond|sem capacity reader_cpu writer_cpu "
                "yield sleep_every seconds\n", argv[0]);
        return 1;
    }

    int mode;
    for (mode = 0; mode < 4; mode++) {
        if (strcmp(argv[1], modes[mode]) == 0) {
            break;
        }
    }
    if (mode == 4) {
        return 1;
    }
    int capacity = parse_number(argv[2], 1, 10000000);
    reader_cpu = parse_number(argv[3], 0, CPU_SETSIZE - 1);
    writer_cpu = parse_number(argv[4], 0, CPU_SETSIZE - 1);
    int yield_before_writer = parse_number(argv[5], 0, 1);
    sleep_every = parse_number(argv[6], 0, 10000000);
    int duration_seconds = parse_number(argv[7], 1, 3600);

    queue_init(&queue, capacity, mode);

    // Замеряем всё время работы, включая дочитывание очереди.
    struct timespec start;
    struct timespec end;
    struct rusage before;
    struct rusage after;
    check(clock_gettime(CLOCK_MONOTONIC, &start) == 0 ? 0 : errno);
    check(getrusage(RUSAGE_SELF, &before) == 0 ? 0 : errno);

    pthread_t reader_thread;
    pthread_t writer_thread;
    check(pthread_create(&reader_thread, NULL, reader, NULL));
    if (yield_before_writer) {
        sched_yield();
    }
    check(pthread_create(&writer_thread, NULL, writer, NULL));

    int last_size = 0;
    double size_sum = 0;
    for (int i = 0; i < duration_seconds; i++) {
        sleep(1);
        last_size = queue_size(&queue);
        size_sum += last_size;
    }

    atomic_store(&stop_requested, 1);
    check(pthread_join(writer_thread, NULL));
    check(pthread_join(reader_thread, NULL));
    check(getrusage(RUSAGE_SELF, &after) == 0 ? 0 : errno);
    check(clock_gettime(CLOCK_MONOTONIC, &end) == 0 ? 0 : errno);

    double wall_seconds = end.tv_sec - start.tv_sec
                        + (end.tv_nsec - start.tv_nsec) / 1e9;
    double user_seconds = timeval_seconds(after.ru_utime) - timeval_seconds(before.ru_utime);
    double system_seconds = timeval_seconds(after.ru_stime) - timeval_seconds(before.ru_stime);
    double cpu_percent = 100 * (user_seconds + system_seconds) / wall_seconds;
    double mean_size = size_sum / duration_seconds;

    printf("%s\t%d\t%d\t%d\t%d\t%d\t"
           "%.6f\t%.6f\t%.6f\t%.2f\t"
           "%d\t%.1f\t%d\t%llu\t%llu\t%llu\t%llu\t%llu\n",
           modes[mode], capacity, reader_cpu, writer_cpu,
           yield_before_writer, sleep_every,
           wall_seconds, user_seconds, system_seconds, cpu_percent,
           last_size, mean_size, queue.count,
           queue.add_attempts, queue.get_attempts,
           queue.added, queue.taken, sequence_errors);

    int failed = sequence_errors != 0
              || queue.added == 0
              || queue.added != queue.taken
              || queue.count != 0;
    queue_destroy(&queue);
    return failed;
}
