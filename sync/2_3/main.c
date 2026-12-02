#define _GNU_SOURCE
#include "storage.h"

#include <errno.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum ReaderKind {
    ASCENDING,
    DESCENDING,
    EQUAL_LENGTH,
    READER_COUNT
};

enum {
    WRITER_COUNT = 3,
    WORKER_COUNT = READER_COUNT + WRITER_COUNT,
    START_PARTICIPANTS = WORKER_COUNT + 1,
    MAX_STORAGE_SIZE = 10000000,
    MAX_RUN_SECONDS = 86400,
    REPORT_INTERVAL_SECONDS = 1,
    DECIMAL_BASE = 10,
    SWAP_CHOICE_COUNT = 2
};

enum {
    XORSHIFT_LEFT_FIRST = 13,
    XORSHIFT_RIGHT = 17,
    XORSHIFT_LEFT_SECOND = 5
};

static const uint32_t RANDOM_SEED_BASE = 123456789u;
static const uint32_t RANDOM_SEED_STEP = 987654321u;

_Atomic unsigned long long iterations[READER_COUNT];
_Atomic unsigned long long pairs[READER_COUNT];
_Atomic unsigned long long swaps[WRITER_COUNT];
static atomic_bool stop_requested;
static volatile sig_atomic_t interrupted;
static Storage storage;
static pthread_barrier_t start_barrier;

typedef struct {
    unsigned id;
    uint32_t random_state;
} ThreadArgument;

static void on_signal(int sig) {
    (void)sig;
    interrupted = 1;
}

static int should_stop(void) {
    return atomic_load(&stop_requested);
}

static uint32_t random_next(uint32_t *state) {
    *state ^= *state << XORSHIFT_LEFT_FIRST;
    *state ^= *state >> XORSHIFT_RIGHT;
    *state ^= *state << XORSHIFT_LEFT_SECOND;
    return *state;
}

static void wait_for_start(void) {
    int error = pthread_barrier_wait(&start_barrier);
    if (error != PTHREAD_BARRIER_SERIAL_THREAD) {
        check(error);
    }
}

static int pair_matches(unsigned reader, size_t left_length, size_t right_length) {
    switch (reader) {
        case ASCENDING:
            return left_length < right_length;
        case DESCENDING:
            return left_length > right_length;
        case EQUAL_LENGTH:
            return left_length == right_length;
        default:
            abort();
    }
}

static void *reader_thread(void *data) {
    unsigned id = ((ThreadArgument *)data)->id;
    Storage *list = &storage;
    wait_for_start();

    while (!should_stop()) {
        unsigned long long count = 0;

        node_lock(list, &list->head, READ_ACCESS);
        Node *current = list->head.next;
        if (current) {
            node_lock(list, current, READ_ACCESS);
        }
        node_unlock(list, &list->head);

        while (current) {
            if (should_stop()) {
                node_unlock(list, current);
                return NULL;
            }
            Node *next = current->next;
            if (!next) {
                node_unlock(list, current);
                break;
            }
            node_lock(list, next, READ_ACCESS);
            size_t current_length = strlen(current->value);
            size_t next_length = strlen(next->value);
            if (pair_matches(id, current_length, next_length)) {
                ++count;
            }
            node_unlock(list, current);
            current = next;
        }
        atomic_store(&pairs[id], count);
        atomic_fetch_add(&iterations[id], 1);
    }
    return NULL;
}

static void swap_neighbors(Node *previous, Node *current, Node *next) {
    current->next = next->next;
    next->next = current;
    previous->next = next;
}

static void *writer_thread(void *data) {
    ThreadArgument *argument = data;
    Storage *list = &storage;
    wait_for_start();

    while (!should_stop()) {
        Node *previous = &list->head;
        node_lock(list, previous, WRITE_ACCESS);
        while (!should_stop()) {
            Node *current = previous->next;
            if (!current) {
                break;
            }
            node_lock(list, current, WRITE_ACCESS);
            Node *next = current->next;
            if (!next) {
                node_unlock(list, current);
                break;
            }
            node_lock(list, next, WRITE_ACCESS);
            int should_swap = random_next(&argument->random_state) % SWAP_CHOICE_COUNT;
            if (should_swap) {
                swap_neighbors(previous, current, next);
                atomic_fetch_add(&swaps[argument->id], 1);
                node_unlock(list, previous);
                node_unlock(list, next);
                previous = current;
            } else {
                node_unlock(list, next);
                node_unlock(list, previous);
                previous = current;
            }
        }
        node_unlock(list, previous);
    }
    return NULL;
}

static unsigned long parse_number(const char *text, unsigned long max) {
    char *end;
    errno = 0;
    unsigned long value = strtoul(text, &end, DECIMAL_BASE);
    if (errno || !*text || *end || text[0] == '-' || value > max) {
        fprintf(stderr, "Invalid number: %s\n", text);
        exit(EXIT_FAILURE);
    }
    return value;
}

static void print_statistics(const char *mode_name, size_t size, unsigned long elapsed) {
    printf("%s\t%zu\t%lu", mode_name, size, elapsed);
    for (int i = 0; i < READER_COUNT; ++i) {
        printf("\t%d", atomic_load(&iterations[i]));
    }
    for (int i = 0; i < READER_COUNT; ++i) {
        printf("\t%d", atomic_load(&pairs[i]));
    }
    for (int i = 0; i < WRITER_COUNT; ++i) {
        printf("\t%d", atomic_load(&swaps[i]));
    }
    putchar('\n');
    fflush(stdout);
}

int main(int argc, char **argv) {
    if (argc < 3 || argc > 4) {
        fprintf(stderr, "Usage: %s spin|mutex|rwlock SIZE [SECONDS; 0 = until Ctrl+C]\n", argv[0]);
        return 1;
    }
    Mode mode;
    if (!strcmp(argv[1], "spin")) {
        mode = SPIN;
    } else if (!strcmp(argv[1], "mutex")) {
        mode = MUTEX;
    } else if (!strcmp(argv[1], "rwlock")) {
        mode = RWLOCK;
    } else {
        fprintf(stderr, "Unknown mode\n");
        return 1;
    }
    size_t size = parse_number(argv[2], MAX_STORAGE_SIZE);
    unsigned long seconds = argc == 4 ? parse_number(argv[3], MAX_RUN_SECONDS) : 0;
    if (!size) {
        fprintf(stderr, "SIZE must be positive\n");
        return 1;
    }
    struct sigaction action = {.sa_handler = on_signal};
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, NULL) || sigaction(SIGTERM, &action, NULL)) {
        perror("sigaction");
        return 1;
    }

    storage_init(&storage, size, mode);
    check(pthread_barrier_init(&start_barrier, NULL, START_PARTICIPANTS));
    pthread_t threads[WORKER_COUNT];
    ThreadArgument arguments[WORKER_COUNT];
    for (unsigned i = 0; i < READER_COUNT; ++i) {
        arguments[i].id = i;
        check(pthread_create(&threads[i], NULL, reader_thread, &arguments[i]));
    }
    for (unsigned i = 0; i < WRITER_COUNT; ++i) {
        unsigned thread_index = i + READER_COUNT;
        arguments[thread_index].id = i;
        arguments[thread_index].random_state = RANDOM_SEED_BASE + thread_index * RANDOM_SEED_STEP;
        check(pthread_create(&threads[thread_index], NULL, writer_thread,
                             &arguments[thread_index]));
    }
    puts("mode\tsize\tseconds\tasc_iter\tdesc_iter\tequal_iter\tasc_pairs\tdesc_pairs\tequal_pairs\tswap0\tswap1\tswap2");
    wait_for_start();
    unsigned long elapsed = 0;
    while (!interrupted && (!seconds || elapsed < seconds)) {
        struct timespec delay = {.tv_sec = REPORT_INTERVAL_SECONDS, .tv_nsec = 0};
        while (nanosleep(&delay, &delay) && errno == EINTR && !interrupted) {
        }
        if (interrupted) {
            break;
        }
        elapsed += REPORT_INTERVAL_SECONDS;
        print_statistics(argv[1], size, elapsed);
    }

    atomic_store(&stop_requested, 1);
    for (int i = 0; i < WORKER_COUNT; ++i) {
        check(pthread_join(threads[i], NULL));
    }
    storage_verify(&storage);
    fprintf(stderr, "verified: %zu nodes, values intact\n", size);
    storage_destroy(&storage);
    check(pthread_barrier_destroy(&start_barrier));
    return 0;
}
