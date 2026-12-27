#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "pages/thread.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#include <time.h>
#endif

#include "spisor/allocation.h"

typedef struct pages_thread {
    void (*run)(void *argument);
    void *argument;
    unsigned delay;
#ifdef _WIN32
    HANDLE handle;
    HANDLE called_off;
#else
    pthread_t handle;
    pthread_mutex_t mutex;
    pthread_cond_t changed;
    int is_called_off;
#endif
} pages_thread;

#ifdef _WIN32
static DWORD WINAPI run_thread(LPVOID argument) {
    pages_thread *thread = argument;
    thread->run(thread->argument);
    return 0;
}

static DWORD WINAPI run_late_thread(LPVOID argument) {
    pages_thread *thread = argument;
    if (WaitForSingleObject(thread->called_off, thread->delay) == WAIT_TIMEOUT) {
        thread->run(thread->argument);
    }
    return 0;
}

static int create(pages_thread *thread) {
    thread->handle = CreateThread(NULL, 0, run_thread, thread, 0, NULL);
    return thread->handle != NULL;
}

static int create_late(pages_thread *thread) {
    thread->called_off = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (thread->called_off == NULL) {
        return 0;
    }
    thread->handle = CreateThread(NULL, 0, run_late_thread, thread, 0, NULL);
    if (thread->handle == NULL) {
        CloseHandle(thread->called_off);
    }
    return thread->handle != NULL;
}

static void wait_for(pages_thread *thread) {
    WaitForSingleObject(thread->handle, INFINITE);
    CloseHandle(thread->handle);
}

static void end_late(pages_thread *thread) {
    SetEvent(thread->called_off);
    wait_for(thread);
    CloseHandle(thread->called_off);
}
#else
static void *run_thread(void *argument) {
    pages_thread *thread = argument;
    thread->run(thread->argument);
    return NULL;
}

static struct timespec moment_after(unsigned milliseconds) {
    struct timespec moment;
    clock_gettime(CLOCK_REALTIME, &moment);
    moment.tv_sec += milliseconds / 1000;
    moment.tv_nsec += (long)(milliseconds % 1000) * 1000000L;
    if (moment.tv_nsec >= 1000000000L) {
        moment.tv_sec++;
        moment.tv_nsec -= 1000000000L;
    }
    return moment;
}

static void *run_late_thread(void *argument) {
    pages_thread *thread = argument;
    const struct timespec due = moment_after(thread->delay);
    int is_due = 0;
    pthread_mutex_lock(&thread->mutex);
    while (!thread->is_called_off && !is_due) {
        is_due = pthread_cond_timedwait(&thread->changed, &thread->mutex, &due) != 0;
    }
    int runs = !thread->is_called_off;
    pthread_mutex_unlock(&thread->mutex);
    if (runs) {
        thread->run(thread->argument);
    }
    return NULL;
}

static int create(pages_thread *thread) {
    return pthread_create(&thread->handle, NULL, run_thread, thread) == 0;
}

static void end_waiting(pages_thread *thread) {
    pthread_cond_destroy(&thread->changed);
    pthread_mutex_destroy(&thread->mutex);
}

static int create_late(pages_thread *thread) {
    if (pthread_mutex_init(&thread->mutex, NULL) != 0) {
        return 0;
    }
    if (pthread_cond_init(&thread->changed, NULL) != 0) {
        pthread_mutex_destroy(&thread->mutex);
        return 0;
    }
    if (pthread_create(&thread->handle, NULL, run_late_thread, thread) != 0) {
        end_waiting(thread);
        return 0;
    }
    return 1;
}

static void wait_for(pages_thread *thread) {
    pthread_join(thread->handle, NULL);
}

static void end_late(pages_thread *thread) {
    pthread_mutex_lock(&thread->mutex);
    thread->is_called_off = 1;
    pthread_cond_signal(&thread->changed);
    pthread_mutex_unlock(&thread->mutex);
    wait_for(thread);
    end_waiting(thread);
}
#endif

static int start_with(int (*create_it)(pages_thread *thread), void **thread, const pages_thread *described) {
    pages_thread *started = spisor_memory_allocate_zeroed(1, sizeof *started);
    if (started == NULL) {
        return 0;
    }
    *started = *described;
    if (!create_it(started)) {
        spisor_memory_release(started);
        return 0;
    }
    *thread = started;
    return 1;
}

static int start(void **thread, void (*run)(void *argument), void *argument) {
    const pages_thread described = {.run = run, .argument = argument};
    return start_with(create, thread, &described);
}

static int start_after(void **thread, unsigned milliseconds, void (*run)(void *argument), void *argument) {
    const pages_thread described = {.run = run, .argument = argument, .delay = milliseconds};
    return start_with(create_late, thread, &described);
}

static void join(void *thread) {
    wait_for(thread);
    spisor_memory_release(thread);
}

static void call_off(void *thread) {
    end_late(thread);
    spisor_memory_release(thread);
}

const pages_threads PAGES_SYSTEM_THREADS = {start, join, start_after, call_off};
