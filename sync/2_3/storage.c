#define _GNU_SOURCE
#include "storage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    LENGTH_MULTIPLIER = 37,
    LENGTH_GROUP_SIZE = 7,
    ALPHABET_SIZE = 26
};

static size_t initial_string_length(size_t node_id) {
    return ((node_id * LENGTH_MULTIPLIER) ^ (node_id / LENGTH_GROUP_SIZE)) % STRING_CAPACITY;
}

void check(int error) {
    if (error) {
        fprintf(stderr, "%s\n", strerror(error));
        exit(EXIT_FAILURE);
    }
}

static void init_lock(Storage *storage, Node *node) {
    if (storage->mode == SPIN) {
        check(pthread_spin_init(&node->spin, PTHREAD_PROCESS_PRIVATE));
    } else if (storage->mode == MUTEX) {
        check(pthread_mutex_init(&node->mutex, NULL));
    } else {
        check(pthread_rwlock_init(&node->rwlock, NULL));
    }
}

void node_lock(Storage *storage, Node *node, Access access) {
    if (storage->mode == SPIN) {
        check(pthread_spin_lock(&node->spin));
    } else if (storage->mode == MUTEX) {
        check(pthread_mutex_lock(&node->mutex));
    } else if (access == WRITE_ACCESS) {
        check(pthread_rwlock_wrlock(&node->rwlock));
    } else {
        check(pthread_rwlock_rdlock(&node->rwlock));
    }
}

void node_unlock(Storage *storage, Node *node) {
    if (storage->mode == SPIN) {
        check(pthread_spin_unlock(&node->spin));
    } else if (storage->mode == MUTEX) {
        check(pthread_mutex_unlock(&node->mutex));
    } else {
        check(pthread_rwlock_unlock(&node->rwlock));
    }
}

void storage_init(Storage *storage, size_t size, Mode mode) {
    *storage = (Storage){.size = size, .mode = mode};
    storage->nodes = calloc(size, sizeof(*storage->nodes));
    if (!storage->nodes) {
        perror("calloc");
        exit(EXIT_FAILURE);
    }
    init_lock(storage, &storage->head);
    storage->head.next = storage->nodes;
    for (size_t i = 0; i < size; ++i) {
        Node *node = &storage->nodes[i];
        node->id = i;
        size_t length = initial_string_length(i);
        memset(node->value, 'a' + i % ALPHABET_SIZE, length);
        node->next = i + 1 < size ? &storage->nodes[i + 1] : NULL;
        init_lock(storage, node);
    }
}

void storage_verify(Storage *storage) {
    unsigned char *seen = calloc(storage->size, 1);
    if (!seen) {
        perror("calloc");
        exit(EXIT_FAILURE);
    }
    size_t count = 0;
    for (Node *node = storage->head.next; node; node = node->next) {
        ++count;
        if (count > storage->size || node->id >= storage->size) {
            abort();
        }
        if (node != &storage->nodes[node->id] || seen[node->id]) {
            abort();
        }
        seen[node->id] = 1;
        size_t length = initial_string_length(node->id);
        if (strnlen(node->value, STRING_CAPACITY) != length) {
            abort();
        }
        for (size_t j = 0; j < length; ++j) {
            if (node->value[j] != (char)('a' + node->id % ALPHABET_SIZE)) {
                abort();
            }
        }
    }
    if (count != storage->size) {
        abort();
    }
    free(seen);
}

static void destroy_lock(Storage *storage, Node *node) {
    if (storage->mode == SPIN) {
        check(pthread_spin_destroy(&node->spin));
    } else if (storage->mode == MUTEX) {
        check(pthread_mutex_destroy(&node->mutex));
    } else {
        check(pthread_rwlock_destroy(&node->rwlock));
    }
}

void storage_destroy(Storage *storage) {
    destroy_lock(storage, &storage->head);
    for (size_t i = 0; i < storage->size; ++i) {
        destroy_lock(storage, &storage->nodes[i]);
    }
    free(storage->nodes);
}
