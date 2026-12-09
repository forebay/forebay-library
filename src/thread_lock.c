#include "thread_lock.h"

#if defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

_Static_assert(sizeof(SRWLOCK) == sizeof(void *), "thread_lock holds an SRWLOCK in its one pointer");

static SRWLOCK *platform_lock(thread_lock *lock) {
    return (SRWLOCK *)&lock->state;
}

int thread_lock_start(thread_lock *lock) {
    InitializeSRWLock(platform_lock(lock));
    return 1;
}

void thread_lock_end(thread_lock *lock) {
    (void)lock;
}

void thread_lock_take(thread_lock *lock) {
    AcquireSRWLockExclusive(platform_lock(lock));
}

void thread_lock_give(thread_lock *lock) {
    ReleaseSRWLockExclusive(platform_lock(lock));
}

#else

int thread_lock_start(thread_lock *lock) {
    return pthread_mutex_init(&lock->state, NULL) == 0;
}

void thread_lock_end(thread_lock *lock) {
    pthread_mutex_destroy(&lock->state);
}

void thread_lock_take(thread_lock *lock) {
    pthread_mutex_lock(&lock->state);
}

void thread_lock_give(thread_lock *lock) {
    pthread_mutex_unlock(&lock->state);
}

#endif
