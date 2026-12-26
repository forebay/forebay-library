#ifndef FOREBAY_PAGES_THREAD_H
#define FOREBAY_PAGES_THREAD_H

/** How the pages' slow work leaves the thread they are drawn on. */
typedef struct pages_threads {
    /** Has `run(argument)` run by itself, held at `*thread` until `join`; 0 when none could start. */
    int (*start)(void **thread, void (*run)(void *argument), void *argument);
    /** Waits until the run returned, and frees what the thread held. */
    void (*join)(void *thread);
} pages_threads;

extern const pages_threads PAGES_SYSTEM_THREADS;

#endif
