#include "support.h"

#include "forebay/routing.h"
#include "threads.h"

/**
 * @file
 * Threads asking one notice ledger at once, each about the same models at the same time, so each model's notice is
 * due exactly once across them however their asks interleave. The models stay under the ledger's bound, so none is
 * forgotten and asked again.
 */

#define THREADS 8
#define MODELS 200
#define TRIALS 50

/** One thread's share of a trial: the ledger it asks and how many notices it was told were due. */
typedef struct asker {
    forebay_notices *notices;
    int due_count;
    int failures;
} asker;

static const forebay_routing_definition *routing(void) {
    return forebay_routing_definition_of();
}

static void ask_every_model(void *argument) {
    asker *thread = argument;
    forebay_notice_due_argument ask = SPISOR_INIT(forebay_notice_due_argument);
    char model[32];
    ask.notices = thread->notices;
    ask.kind = FOREBAY_NOTICE_FALLBACK;
    ask.model = model;
    ask.now = 1000;
    for (int number = 0; number < MODELS; number++) {
        forebay_notice_due_answer answer = SPISOR_INIT(forebay_notice_due_answer);
        spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
        snprintf(model, sizeof model, "model-%d", number);
        if (routing()->notice_due(NULL, &ask, &answer, &refusal) != SPISOR_OK) {
            thread->failures++;
        }
        thread->due_count += (int)answer.due;
        routing()->release_refusal(NULL, &refusal);
    }
}

/** Answers how many notices were due across every thread of one trial, or -1 when a thread failed. */
static int due_across_threads(void) {
    forebay_notices *notices = NULL;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    asker askers[THREADS];
    test_thread threads[THREADS];
    int started = 0;
    int total = 0;
    if (routing()->notices_open(NULL, &notices, &refusal) != SPISOR_OK) {
        return -1;
    }
    while (started < THREADS) {
        askers[started] = (asker){notices, 0, 0};
        if (!start_test_thread(&threads[started], ask_every_model, &askers[started])) {
            total = -1;
            break;
        }
        started++;
    }
    for (int index = 0; index < started; index++) {
        join_test_thread(&threads[index]);
        total = askers[index].failures != 0 || total < 0 ? -1 : total + askers[index].due_count;
    }
    routing()->release_notices(NULL, notices);
    return total;
}

int main(void) {
    for (int trial = 0; trial < TRIALS; trial++) {
        int due = due_across_threads();
        if (due != MODELS) {
            support_failf("concurrent asks", "trial %d told %d notices due, expected each of %d once", trial, due,
                          MODELS);
            break;
        }
    }
    printf("routing_notices_concurrent_test: %d trials of %d threads asking about %d models\n", TRIALS, THREADS,
           MODELS);
    return support_summary("routing_notices_concurrent_test");
}
