#include "pages/thread.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

#include "spisor/allocation.h"

typedef struct pages_thread {
    void (*run)(void *argument);
    void *argument;
#ifdef _WIN32
    HANDLE handle;
#else
    pthread_t handle;
#endif
} pages_thread;

#ifdef _WIN32
static DWORD WINAPI run_thread(LPVOID argument) {
    pages_thread *thread = argument;
    thread->run(thread->argument);
    return 0;
}

static int create(pages_thread *thread) {
    thread->handle = CreateThread(NULL, 0, run_thread, thread, 0, NULL);
    return thread->handle != NULL;
}

static void wait_for(pages_thread *thread) {
    WaitForSingleObject(thread->handle, INFINITE);
    CloseHandle(thread->handle);
}
#else
static void *run_thread(void *argument) {
    pages_thread *thread = argument;
    thread->run(thread->argument);
    return NULL;
}

static int create(pages_thread *thread) {
    return pthread_create(&thread->handle, NULL, run_thread, thread) == 0;
}

static void wait_for(pages_thread *thread) {
    pthread_join(thread->handle, NULL);
}
#endif

static int start(void **thread, void (*run)(void *argument), void *argument) {
    pages_thread *started = spisor_memory_allocate_zeroed(1, sizeof *started);
    if (started == NULL) {
        return 0;
    }
    started->run = run;
    started->argument = argument;
    if (!create(started)) {
        spisor_memory_release(started);
        return 0;
    }
    *thread = started;
    return 1;
}

static void join(void *thread) {
    wait_for(thread);
    spisor_memory_release(thread);
}

const pages_threads PAGES_SYSTEM_THREADS = {start, join};
