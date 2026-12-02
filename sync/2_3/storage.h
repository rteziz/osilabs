#ifndef STORAGE_H
#define STORAGE_H

#include <pthread.h>
#include <stddef.h>

enum { STRING_CAPACITY = 100 };

typedef enum {
    SPIN,
    MUTEX,
    RWLOCK
} Mode;

typedef enum {
    READ_ACCESS,
    WRITE_ACCESS
} Access;

typedef struct Node {
    char value[STRING_CAPACITY];
    struct Node *next;
    size_t id;
    union {
        pthread_spinlock_t spin;
        pthread_mutex_t mutex;
        pthread_rwlock_t rwlock;
    } sync;
} Node;

typedef struct {
    Node head;
    Node *nodes;
    size_t size;
    Mode mode;
} Storage;

void check(int error);
void storage_init(Storage *storage, size_t size, Mode mode);
void node_lock(Storage *storage, Node *node, Access access);
void node_unlock(Storage *storage, Node *node);
void storage_verify(Storage *storage);
void storage_destroy(Storage *storage);
#endif
