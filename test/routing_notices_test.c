#include "support.h"

#include <math.h>

#include "forebay/routing.h"

/**
 * @file
 * routing's notice ledger through its definition, one scenario per function: each asks whether notices of a kind and
 * model are due at a time, and checks the answers in order.
 */

#define WINDOW 60000.0
#define MOST_RECORDED 256

static const forebay_routing_definition *routing(void) {
    return forebay_routing_definition_of();
}

static forebay_notices *opened_ledger(const char *label) {
    forebay_notices *notices = NULL;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    if (routing()->notices_open(NULL, &notices, &refusal) != SPISOR_OK || notices == NULL) {
        support_fail(label, "the ledger did not open");
    }
    routing()->release_refusal(NULL, &refusal);
    return notices;
}

static spisor_status ask(forebay_notices *notices, uint32_t kind, const char *model, double now, uint32_t *due) {
    forebay_notice_due_argument argument = SPISOR_INIT(forebay_notice_due_argument);
    forebay_notice_due_answer answer = SPISOR_INIT(forebay_notice_due_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    argument.notices = notices;
    argument.kind = kind;
    argument.model = model;
    argument.now = now;
    answer.due = 7;
    spisor_status status = routing()->notice_due(NULL, &argument, &answer, &refusal);
    routing()->release_refusal(NULL, &refusal);
    *due = answer.due;
    return status;
}

static void expect_due(forebay_notices *notices, uint32_t kind, const char *model, double now, uint32_t expected,
                       const char *label) {
    uint32_t due = 7;
    spisor_status status = ask(notices, kind, model, now, &due);
    if (status != SPISOR_OK || due != expected) {
        support_failf(label, "%s of kind %u at %.0f answered status %d, due %u, expected due %u", model,
                      (unsigned)kind, now, (int)status, (unsigned)due, (unsigned)expected);
    }
}

static void expect_switch(forebay_notices *notices, const char *model, double now, uint32_t expected,
                          const char *label) {
    expect_due(notices, FOREBAY_NOTICE_MODEL_SWITCHED, model, now, expected, label);
}

static void a_notice_is_due_once_and_refused_within_the_window(void) {
    const char *label = "a_notice_is_due_once_and_refused_within_the_window";
    forebay_notices *notices = opened_ledger(label);
    expect_switch(notices, "acme-large-1", 1000, 1, label);
    expect_switch(notices, "acme-large-1", 1000, 0, label);
    expect_switch(notices, "acme-large-1", 1000 + WINDOW - 1, 0, label);
    routing()->release_notices(NULL, notices);
}

static void a_notice_is_due_again_at_and_after_the_window(void) {
    const char *label = "a_notice_is_due_again_at_and_after_the_window";
    forebay_notices *notices = opened_ledger(label);
    expect_switch(notices, "acme-large-1", 1000, 1, label);
    expect_switch(notices, "acme-large-1", 1000 + WINDOW, 1, label);
    expect_switch(notices, "acme-large-1", 1000 + WINDOW + 1, 0, label);
    expect_switch(notices, "acme-large-1", 1000 + 3 * WINDOW, 1, label);
    routing()->release_notices(NULL, notices);
}

static void a_notice_recorded_after_now_is_within_the_window(void) {
    const char *label = "a_notice_recorded_after_now_is_within_the_window";
    forebay_notices *notices = opened_ledger(label);
    expect_switch(notices, "acme-large-1", 100000, 1, label);
    expect_switch(notices, "acme-large-1", 50000, 0, label);
    routing()->release_notices(NULL, notices);
}

static void kinds_and_models_are_recorded_apart(void) {
    const char *label = "kinds_and_models_are_recorded_apart";
    forebay_notices *notices = opened_ledger(label);
    expect_switch(notices, "acme-large-1", 1000, 1, label);
    expect_due(notices, FOREBAY_NOTICE_HEALED, "acme-large-1", 1000, 1, label);
    expect_due(notices, FOREBAY_NOTICE_FALLBACK, "acme-large-1", 1000, 1, label);
    expect_due(notices, FOREBAY_NOTICE_RATE_LIMITED, "acme-large-1", 1000, 1, label);
    expect_switch(notices, "acme-small-1", 1000, 1, label);
    expect_switch(notices, "", 1000, 1, label);
    expect_switch(notices, "acme-large-1", 1000, 0, label);
    expect_due(notices, FOREBAY_NOTICE_RATE_LIMITED, "acme-large-1", 1000, 0, label);
    expect_switch(notices, "", 1000, 0, label);
    routing()->release_notices(NULL, notices);
}

static void model_named(int number, char *model, size_t room) {
    snprintf(model, room, "model-%d", number);
}

/** Records `count` models from `first`, the one numbered `first + index` shown at `now_of_first + index`. */
static void record_models(forebay_notices *notices, int first, int count, double now_of_first, const char *label) {
    char model[32];
    for (int index = 0; index < count; index++) {
        model_named(first + index, model, sizeof model);
        expect_switch(notices, model, now_of_first + index, 1, label);
    }
}

static void expect_model(forebay_notices *notices, int number, double now, uint32_t expected, const char *label) {
    char model[32];
    model_named(number, model, sizeof model);
    expect_switch(notices, model, now, expected, label);
}

static void a_full_ledger_forgets_the_earliest_inside_the_window(void) {
    const char *label = "a_full_ledger_forgets_the_earliest_inside_the_window";
    forebay_notices *notices = opened_ledger(label);
    double now = 1000 + MOST_RECORDED;
    record_models(notices, 0, MOST_RECORDED, 1000, label);
    expect_model(notices, MOST_RECORDED, now, 1, label);
    expect_model(notices, 1, now, 0, label);
    expect_model(notices, MOST_RECORDED - 1, now, 0, label);
    expect_model(notices, 0, now, 1, label);
    expect_model(notices, 2, now, 0, label);
    expect_model(notices, 1, now, 1, label);
    routing()->release_notices(NULL, notices);
}

static void a_full_ledger_forgets_those_outside_the_window_and_keeps_the_rest(void) {
    const char *label = "a_full_ledger_forgets_those_outside_the_window_and_keeps_the_rest";
    forebay_notices *notices = opened_ledger(label);
    const int outside = 10;
    double now = 200000;
    record_models(notices, 0, outside, 0, label);
    record_models(notices, outside, MOST_RECORDED - outside, now - WINDOW + 1, label);
    record_models(notices, MOST_RECORDED, outside, now, label);
    for (int number = outside; number < MOST_RECORDED; number++) {
        expect_model(notices, number, now, 0, label);
    }
    routing()->release_notices(NULL, notices);
}

static void expect_malformed(forebay_notices *notices, uint32_t kind, const char *model, double now,
                             const char *label) {
    uint32_t due = 7;
    spisor_status status = ask(notices, kind, model, now, &due);
    if (status != SPISOR_MALFORMED || due != 0) {
        support_failf(label, "answered status %d, due %u, expected MALFORMED and due 0", (int)status, (unsigned)due);
    }
}

static void refuses_a_malformed_ask(void) {
    forebay_notices *notices = opened_ledger("refuses_a_malformed_ask");
    expect_malformed(NULL, FOREBAY_NOTICE_FALLBACK, "acme-large-1", 1000, "a NULL ledger");
    expect_malformed(notices, FOREBAY_NOTICE_FALLBACK, NULL, 1000, "a NULL model");
    expect_malformed(notices, 0, "acme-large-1", 1000, "kind 0");
    expect_malformed(notices, FOREBAY_NOTICE_RATE_LIMITED + 1, "acme-large-1", 1000, "a kind past the last");
    expect_malformed(notices, FOREBAY_NOTICE_FALLBACK, "acme-large-1", NAN, "a now that is not a number");
    expect_malformed(notices, FOREBAY_NOTICE_FALLBACK, "acme-large-1", INFINITY, "an infinite now");
    expect_due(notices, FOREBAY_NOTICE_FALLBACK, "acme-large-1", 1000, 1, "a malformed ask recorded nothing");
    routing()->release_notices(NULL, notices);
}

static void refuses_a_malformed_open(void) {
    forebay_notices *notices = opened_ledger("refuses_a_malformed_open");
    forebay_notices *held = notices;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    if (routing()->notices_open(NULL, NULL, &refusal) != SPISOR_MALFORMED) {
        support_fail("refuses_a_malformed_open", "a NULL handle was not refused");
    }
    routing()->release_refusal(NULL, &refusal);
    if (routing()->notices_open(NULL, &notices, &refusal) != SPISOR_MALFORMED || notices != held) {
        support_fail("refuses_a_malformed_open", "a handle holding a ledger was not refused as it was");
    }
    routing()->release_refusal(NULL, &refusal);
    routing()->release_notices(NULL, notices);
    routing()->release_notices(NULL, NULL);
}

int main(void) {
    a_notice_is_due_once_and_refused_within_the_window();
    a_notice_is_due_again_at_and_after_the_window();
    a_notice_recorded_after_now_is_within_the_window();
    kinds_and_models_are_recorded_apart();
    a_full_ledger_forgets_the_earliest_inside_the_window();
    a_full_ledger_forgets_those_outside_the_window_and_keeps_the_rest();
    refuses_a_malformed_ask();
    refuses_a_malformed_open();
    return support_summary("routing_notices_test");
}
