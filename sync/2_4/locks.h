#ifndef LOCKS_H
#define LOCKS_H

#include <stdatomic.h>
#include <stdint.h>

/* Linux futex требует выровненное!!!!!!! 32-битное слово. */
typedef struct { _Alignas(4) _Atomic uint32_t state; } spinlock_t;
typedef struct { _Alignas(4) _Atomic uint32_t state; } mutex_t;

void spinlock_init(spinlock_t *lock);
void spinlock_lock(spinlock_t *lock);
void spinlock_unlock(spinlock_t *lock);
void mutex_init(mutex_t *lock);
void mutex_lock(mutex_t *lock);
void mutex_unlock(mutex_t *lock);
#endif
