#define _POSIX_C_SOURCE 200809L
#include "locks.h"
#include <errno.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static spinlock_t spin;
static mutex_t mutex;
static uint64_t counter;
static unsigned long iterations;
static int use_mutex;

static void *worker(void *arg){
    (void)arg;
    for (unsigned long i = 0; i < iterations; ++i) {
        if (use_mutex) mutex_lock(&mutex);
        else spinlock_lock(&spin);
        ++counter;
        if (use_mutex) mutex_unlock(&mutex);
        else spinlock_unlock(&spin);
    }
    return NULL;
}

static unsigned long number(const char *s, unsigned long max){
    char *end;
    errno = 0;
    unsigned long n = strtoul(s, &end, 10);
    if (errno || s[0] < '0' || s[0] > '9' || *end || n == 0 || n > max) {
        fprintf(stderr, "Invalid positive integer: %s (maximum %lu)\n", s, max);
        exit(EXIT_FAILURE);
    }
    return n;
}

int main(int argc, char **argv){
    if (argc < 2 || argc > 4 ||
        (strcmp(argv[1], "spin") && strcmp(argv[1], "mutex"))) {
        fprintf(stderr, "Usage: %s spin|mutex [threads=4] [iterations=100000]\n", argv[0]);
        return EXIT_FAILURE;
    }
    use_mutex = !strcmp(argv[1], "mutex");
    unsigned long count = argc > 2 ? number(argv[2], 256) : 4;
    iterations = argc > 3 ? number(argv[3], 1000000000UL) : 100000;
    pthread_t *threads = calloc(count, sizeof(*threads));
    if (!threads) { perror("calloc"); return EXIT_FAILURE; }
    spinlock_init(&spin);
    mutex_init(&mutex);
    for (unsigned long i = 0; i < count; ++i) {
        int rc = pthread_create(&threads[i], NULL, worker, NULL);
        if (rc) { fprintf(stderr, "pthread_create: %s\n", strerror(rc)); exit(EXIT_FAILURE); }
    }
    for (unsigned long i = 0; i < count; ++i) {
        int rc = pthread_join(threads[i], NULL);
        if (rc) { fprintf(stderr, "pthread_join: %s\n", strerror(rc)); exit(EXIT_FAILURE); }
    }
    uint64_t expected = (uint64_t)count * iterations;
    printf("%s: threads=%lu counter=%" PRIu64 " expected=%" PRIu64 " %s\n",
           argv[1], count, counter, expected, counter == expected ? "OK" : "FAIL");
    free(threads);
    return counter == expected ? EXIT_SUCCESS : EXIT_FAILURE;
}
