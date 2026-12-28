#ifndef FOREBAY_TEST_PAGES_ADDING_H
#define FOREBAY_TEST_PAGES_ADDING_H

/** @file The orchard's pages walked by one thread, and Kiln added to it with a key, whose page is seen, left or closed. */

#include "pages_orchard.h"
#include "support.h"

#define CANCELLED "the action was cancelled before it finished"

static inline void expect(const char *label, int holds) {
    support_case_count++;
    if (!holds) {
        support_failf(label, "the page is\n%s", terminal.page);
    }
}

static inline void begin(const char *page) {
    two_connectors();
    if (open_pages_here() != SPISOR_OK) {
        support_fail("open", "refused");
        exit(1);
    }
    terminal_open(&terminal, page);
}

static inline void settle(void) {
    run_all_work();
    terminal_tell(&terminal);
}

static inline void begin_adding(const char *key) {
    begin("reach/add");
    settle();
    terminal_enter(&terminal, "ready/quince/add/kiln");
    terminal_fill(&terminal, "key", key);
}

static inline void answer_adding(const char *result, const char *failure) {
    services.answers[2] = (stand_in_answer){"quince", "add", result, failure};
    terminal_enter(&terminal, "send");
    settle();
}

static inline void leave_the_page(void) {
    terminal_escape(&terminal);
}

/** Sends the key Kiln takes and leaves the page while it is tried, which then comes to what is given. */
static inline void leave_adding(const char *result, const char *failure, const char *stopped_as) {
    begin_adding(TYPED_KEY);
    services.meanwhile = leave_the_page;
    services.stopped_as = stopped_as;
    answer_adding(result, failure);
}

static inline void close_at_once(void) {
    pages_definition()->close(NULL, pages);
    pages = NULL;
}

static inline void open_again(void) {
    terminal_begin(&terminal);
    services.stopped_as = NULL;
    if (open_pages_here() != SPISOR_OK) {
        support_fail("open", "refused");
        exit(1);
    }
    terminal_open(&terminal, "reach/providers");
    settle();
}

/** Runs what adds Kiln to its end, which no page is told of any more. */
static inline void end_undrawn(const char *result, const char *failure) {
    begin_adding(TYPED_KEY);
    services.answers[2] = (stand_in_answer){"quince", "add", result, failure};
    terminal_enter(&terminal, "send");
    run_all_work();
}

#endif
