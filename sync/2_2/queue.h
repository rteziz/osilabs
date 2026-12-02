#ifndef QUEUE_H
#define QUEUE_H

#include <pthread.h>
#include <semaphore.h>
#include <stdint.h>

enum { SPIN, MUTEX, COND, SEM };

typedef struct node {
    uint64_t value;
    struct node *next;
} node_t;

typedef struct {
    node_t *first;
    node_t *last;
    int count;
    int capacity;
    int mode;
    int closed;

    unsigned long long add_attempts;
    unsigned long long get_attempts;
    unsigned long long added;
    unsigned long long taken;

    pthread_spinlock_t spin;
    pthread_mutex_t mutex;
    pthread_cond_t not_empty;
    pthread_cond_t not_full;
    sem_t items;
    sem_t slots;
} queue_t;

void check(int error);
void queue_init(queue_t *queue, int capacity, int mode);
int queue_add(queue_t *queue, uint64_t value);
int queue_get(queue_t *queue, uint64_t *value);
void queue_close(queue_t *queue);
int queue_size(queue_t *queue);
void queue_destroy(queue_t *queue);
#endif
