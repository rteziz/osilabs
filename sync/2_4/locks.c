#define _GNU_SOURCE
#include "locks.h"
#include <errno.h>
#include <linux/futex.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <unistd.h>


static int try_lock(_Atomic uint32_t *state){
    uint32_t expected = 0;
    return atomic_compare_exchange_strong(state, &expected, 1);
}

static void init(_Atomic uint32_t *state){
    atomic_init(state, 0);
    if (!atomic_is_lock_free(state)) {
        fputs("32-bit atomic operations must be lock-free\n", stderr);
        abort();
    }
}

void spinlock_init(spinlock_t *lock) { init(&lock->state); }
void spinlock_lock(spinlock_t *lock){
    while (!try_lock(&lock->state)) {}
}
void spinlock_unlock(spinlock_t *lock){
    atomic_store(&lock->state, 0);
}

void mutex_init(mutex_t *lock) { init(&lock->state); }
void mutex_lock(mutex_t *lock){
    while (!try_lock(&lock->state)) {
        long rc = syscall(SYS_futex, &lock->state, FUTEX_WAIT_PRIVATE, 1, NULL, NULL, 0); //syscall(SYS_futex, uaddr, op, val, timeout_or_val2 , unused, unused);
        if (rc == -1 && errno != EAGAIN && errno != EINTR) {
            perror("FUTEX_WAIT_PRIVATE");
            abort();
        }
    }
}
void mutex_unlock(mutex_t *lock){
    atomic_store(&lock->state, 0);
    if (syscall(SYS_futex, &lock->state, FUTEX_WAKE_PRIVATE, 1, NULL, NULL, 0) == -1) { //syscall(SYS_futex, uaddr, op, val, unused , unused, unused);
        perror("FUTEX_WAKE_PRIVATE");
        abort();
    }
}
