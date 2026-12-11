#define _GNU_SOURCE
#include "queue.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void check(int error) {
    if (error) {
        fprintf(stderr, "%s\n", strerror(error));
        exit(1);
    }
}

static void queue_lock(queue_t *queue) {
    if (queue->mode == SPIN) {
        check(pthread_spin_lock(&queue->spin));
    } else {
        check(pthread_mutex_lock(&queue->mutex));
    }
}

static void queue_unlock(queue_t *queue) {
    if (queue->mode == SPIN) {
        check(pthread_spin_unlock(&queue->spin));
    } else {
        check(pthread_mutex_unlock(&queue->mutex));
    }
}

static void wait_semaphore(sem_t *semaphore) {
    while (sem_wait(semaphore) != 0) {
        if (errno != EINTR) {
            check(errno);
        }
    }
}

static void post_semaphore(sem_t *semaphore) {
    if (sem_post(semaphore) != 0) {
        check(errno);
    }
}

void queue_init(queue_t *queue, int capacity, int mode) {
    memset(queue, 0, sizeof(*queue));
    queue->capacity = capacity;
    queue->mode = mode;
    if (mode == SPIN) {
        check(pthread_spin_init(&queue->spin, PTHREAD_PROCESS_PRIVATE));
    } else {
        check(pthread_mutex_init(&queue->mutex, NULL));
    }
    if (mode == COND) {
        check(pthread_cond_init(&queue->not_empty, NULL));
        check(pthread_cond_init(&queue->not_full, NULL));
    }
    if (mode == SEM) {
        if (sem_init(&queue->items, 0, 0) != 0) {
            check(errno);
        }
        if (sem_init(&queue->slots, 0, capacity) != 0) {
            check(errno);
        }
    }
}

int queue_add(queue_t *queue, uint64_t value) {
    if (queue->mode == SEM) {
        wait_semaphore(&queue->slots); //чтение
    }

    queue_lock(queue);
    queue->add_attempts++;
    while (queue->mode == COND && queue->count == queue->capacity) {
        check(pthread_cond_wait(&queue->not_full, &queue->mutex));
    }

    if (queue->count == queue->capacity) {
        queue_unlock(queue);
        return 0;
    }

    node_t *node = malloc(sizeof(*node));
    if (node == NULL) {
        perror("malloc");
        abort();
    }
    node->value = value;
    node->next = NULL;
    if (queue->last) {
        queue->last->next = node;
    } else {
        queue->first = node;
    }
    queue->last = node;
    queue->count++;
    queue->added++;
    assert(queue->count <= queue->capacity);
    if (queue->mode == COND) {
        check(pthread_cond_signal(&queue->not_empty));
    }
    queue_unlock(queue);
    if (queue->mode == SEM) {
        post_semaphore(&queue->items); //запись
    }
    return 1;
}

int queue_get(queue_t *queue, uint64_t *value) {
    if (queue->mode == SEM) {
        wait_semaphore(&queue->items); //запись
    }

    queue_lock(queue);
    queue->get_attempts++;
    while (queue->mode == COND && queue->count == 0 && !queue->closed) {
        check(pthread_cond_wait(&queue->not_empty, &queue->mutex));
    }

    if (!queue->count) {
        int result = queue->closed ? -1 : 0;
        queue_unlock(queue);
        return result;
    }

    node_t *node = queue->first;
    *value = node->value;
    queue->first = node->next;
    if (!queue->first) {
        queue->last = NULL;
    }
    free(node);
    queue->count--;
    queue->taken++;
    assert(queue->count >= 0);
    if (queue->mode == COND) {
        check(pthread_cond_signal(&queue->not_full));
    }
    queue_unlock(queue);
    if (queue->mode == SEM) {
        post_semaphore(&queue->slots); //чтение
    }
    return 1;
}

void queue_close(queue_t *queue) {
    queue_lock(queue);
    queue->closed = 1;
    if (queue->mode == COND) {
        check(pthread_cond_signal(&queue->not_empty));
    }
    queue_unlock(queue);
    if (queue->mode == SEM) {
        post_semaphore(&queue->items);
    }
}

int queue_size(queue_t *queue) {
    queue_lock(queue);
    int size = queue->count;
    assert(queue->added - queue->taken == (unsigned long long)size);
    queue_unlock(queue);
    return size;
}

void queue_destroy(queue_t *queue) {
    assert(!queue->first && queue->count == 0);
    if (queue->mode == SPIN) {
        check(pthread_spin_destroy(&queue->spin));
    } else {
        check(pthread_mutex_destroy(&queue->mutex));
    }
    if (queue->mode == COND) {
        check(pthread_cond_destroy(&queue->not_empty));
        check(pthread_cond_destroy(&queue->not_full));
    }
    if (queue->mode == SEM) {
        if (sem_destroy(&queue->items) != 0) {
            check(errno);
        }
        if (sem_destroy(&queue->slots) != 0) {
            check(errno);
        }
    }
}
