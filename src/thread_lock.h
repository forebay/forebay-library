#ifndef FOREBAY_THREAD_LOCK_H
#define FOREBAY_THREAD_LOCK_H

/**
 * A lock between the threads of one process, not reentrant.
 *
 * @implNote spisor/lock.h locks a file between processes, so state held only in memory takes this one. One pointer
 * wide on Windows, what an SRWLOCK is, so this header needs none of the platform's.
 */
#if defined(_WIN32)
typedef struct thread_lock {
    void *state;
} thread_lock;
#else
#include <pthread.h>
typedef struct thread_lock {
    pthread_mutex_t state;
} thread_lock;
#endif

/** Readies a lock nothing holds; answers 0 when the platform could not. */
int thread_lock_start(thread_lock *lock);

/** Ends a lock nothing holds. */
void thread_lock_end(thread_lock *lock);

void thread_lock_take(thread_lock *lock);

void thread_lock_give(thread_lock *lock);

#endif
