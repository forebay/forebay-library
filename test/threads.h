#ifndef FOREBAY_TEST_THREADS_H
#define FOREBAY_TEST_THREADS_H

/**
 * @file
 * A thread a test starts and joins, on the platform's own.
 */

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <pthread.h>
#endif

typedef struct test_thread {
    void (*body)(void *argument);
    void *argument;
#if defined(_WIN32)
    HANDLE platform_thread;
#else
    pthread_t platform_thread;
#endif
} test_thread;

#if defined(_WIN32)

static DWORD WINAPI run_test_thread(LPVOID argument) {
    test_thread *thread = argument;
    thread->body(thread->argument);
    return 0;
}

static inline int start_test_thread(test_thread *thread, void (*body)(void *argument), void *argument) {
    thread->body = body;
    thread->argument = argument;
    thread->platform_thread = CreateThread(NULL, 0, run_test_thread, thread, 0, NULL);
    return thread->platform_thread != NULL;
}

static inline void join_test_thread(test_thread *thread) {
    WaitForSingleObject(thread->platform_thread, INFINITE);
    CloseHandle(thread->platform_thread);
}

#else

static void *run_test_thread(void *argument) {
    test_thread *thread = argument;
    thread->body(thread->argument);
    return NULL;
}

static inline int start_test_thread(test_thread *thread, void (*body)(void *argument), void *argument) {
    thread->body = body;
    thread->argument = argument;
    return pthread_create(&thread->platform_thread, NULL, run_test_thread, thread) == 0;
}

static inline void join_test_thread(test_thread *thread) {
    pthread_join(thread->platform_thread, NULL);
}

#endif

#endif
