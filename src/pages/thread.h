#ifndef FOREBAY_PAGES_THREAD_H
#define FOREBAY_PAGES_THREAD_H

/** How the pages' slow work leaves the thread they are drawn on. */
typedef struct pages_threads {
    /** Has `run(argument)` run by itself, held at `*thread` until `join`; 0 when none could start. */
    int (*start)(void **thread, void (*run)(void *argument), void *argument);
    /** Waits until the run returned, and frees what the thread held. */
    void (*join)(void *thread);
    /** Like `start`, but the run begins only after so many milliseconds; held until `call_off`. */
    int (*start_after)(void **thread, unsigned milliseconds, void (*run)(void *argument), void *argument);
    /** Has a run that has not begun never begin, waits for one that has, and frees what the thread held. */
    void (*call_off)(void *thread);
} pages_threads;

extern const pages_threads PAGES_SYSTEM_THREADS;

#endif
