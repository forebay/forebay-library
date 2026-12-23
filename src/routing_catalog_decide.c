#include <string.h>

#include "definition_support.h"
#include "routing_catalog_state.h"
#include "routing_limits.h"

#define ROUND_RULE "a round the catalog started, or 0 for a period timer"
#define AWAITED_RULE "an implementation whose ask the round awaits"

static int is_open(const catalog_round *round) {
    return round != NULL && !round->closed;
}

/**
 * Whether the event's ordered list differs from the one the latest round asked, every list being new before the first.
 *
 * @implNote So a catalog that starts with none derives its map too, which a step needs to know a mapped model by.
 */
static int is_changed(const catalog_round *round, const forebay_catalog_event_argument *event) {
    if (round == NULL || round->count != event->implementation_count) {
        return 1;
    }
    for (size_t index = 0; index < round->count; index++) {
        if (strcmp(round->implementations[index], event->implementations[index]) != 0) {
            return 1;
        }
    }
    return 0;
}

static int is_within_the_interval(const catalog_round *round, double now) {
    forebay_limits_answer limits = SPISOR_INIT(forebay_limits_answer);
    routing_read_limits(&limits);
    return round != NULL && now - round->started < (double)limits.rederive_interval_milliseconds;
}

static int is_request(const forebay_catalog_event_argument *event) {
    return event->kind == FOREBAY_CATALOG_READ || event->kind == FOREBAY_CATALOG_NO_MODEL;
}

/** Whether an unchanged list asks a new round while none is open: a period, a MODEL_GONE, or a NO_MODEL past the interval. */
static int asks_again(const catalog_round *round, const forebay_catalog_event_argument *event) {
    if (is_open(round) || event->kind == FOREBAY_CATALOG_READ) {
        return 0;
    }
    return event->kind != FOREBAY_CATALOG_NO_MODEL || !is_within_the_interval(round, event->now);
}

/** @implNote The map is derived as the round starts, since an implementation that left serves no slot any more. */
static void start_round(const catalog_round *round, const forebay_catalog_event_argument *event, catalog_plan *plan) {
    plan->starts = 1;
    plan->derives = 1;
    plan->supersedes = is_open(round);
    if (event->implementation_count == 0) {
        plan->closes = 1;
        plan->warns_none_runs = round == NULL || round->count > 0;
    } else {
        plan->waits = is_request(event);
    }
}

/** Has a round ask again for settings that changed, since a changed setting may go with a changed list of models. */
void routing_catalog_decide_settings(const forebay_catalog *catalog, const forebay_catalog_event_argument *event,
                                     catalog_plan *plan) {
    if (!plan->starts) {
        start_round(catalog->round, event, plan);
    }
    plan->takes_settings = 1;
}

/** A READ, a NO_MODEL or a period: a change starts a round, an open round is waited on, or one is asked again. */
static void decide_request(const forebay_catalog *catalog, const forebay_catalog_event_argument *event,
                           catalog_plan *plan) {
    const catalog_round *round = catalog->round;
    if (is_changed(round, event) || asks_again(round, event)) {
        start_round(round, event, plan);
    } else {
        plan->waits = is_open(round) && is_request(event);
    }
    plan->sets_period = event->kind == FOREBAY_CATALOG_TIMER;
}

static int is_started(const catalog_round *round, uint64_t id) {
    return id != 0 && round != NULL && id <= round->id;
}

/** The index of `implementation` among those the round waits for, or the round's count for none. */
static size_t index_of(const catalog_round *round, const char *implementation) {
    size_t index = 0;
    while (index < round->count && strcmp(round->implementations[index], implementation) != 0) {
        index++;
    }
    return index;
}

static int is_last_awaited(const catalog_round *round, size_t answered) {
    for (size_t index = 0; index < round->count; index++) {
        if (index != answered && !round->asks[index].is_settled) {
            return 0;
        }
    }
    return !round->asks[answered].is_settled;
}

/** Whether the answer is to an ask the catalog made and has no answer to yet, as far as it still knows. */
static int is_owed(const catalog_round *round, size_t index, uint64_t asked_in) {
    if (index == round->count) {
        return asked_in < round->id;
    }
    const catalog_ask *ask = &round->asks[index];
    return asked_in < ask->round || (asked_in == ask->round && ask->is_out);
}

/**
 * Whether an answer that is owed counts: one to the last ask always, and one to an older ask while the round waits for
 * the implementation and no newer one is kept.
 *
 * @implNote An implementation that needs longer than the rounds are apart would else never be heard.
 */
static int counts(const catalog_round *round, size_t index, const forebay_catalog_event_argument *event) {
    if (index == round->count || event->round == round->asks[index].round) {
        return index < round->count;
    }
    return !event->failed && !round->asks[index].is_settled && event->round > round->asks[index].answered;
}

static spisor_status decide_answered(const catalog_round *round, const forebay_catalog_event_argument *event,
                                     catalog_plan *plan, spisor_refusal *refusal) {
    if (!is_started(round, event->round)) {
        return forebay_refuse_member(refusal, "round", ROUND_RULE);
    }
    size_t index = index_of(round, event->implementation);
    if (!is_owed(round, index, event->round)) {
        return forebay_refuse_member(refusal, "implementation", AWAITED_RULE);
    }
    plan->warns_failure = event->failed != 0;
    if (!counts(round, index, event)) {
        return SPISOR_OK;
    }
    plan->answers = 1;
    plan->answered = index;
    plan->answered_round = event->round;
    plan->stores = !event->failed;
    plan->derives = !event->failed;
    if (!round->closed && is_last_awaited(round, index)) {
        plan->closes = 1;
        plan->clears_close_timer = 1;
    }
    return SPISOR_OK;
}

void routing_catalog_settle_malformed(forebay_catalog *catalog, const forebay_catalog_event_argument *event) {
    catalog_round *round = catalog->round;
    size_t index = round == NULL || event->implementation == NULL ? 0 : index_of(round, event->implementation);
    if (round == NULL || event->implementation == NULL || index == round->count) {
        return;
    }
    catalog_ask *ask = &round->asks[index];
    if (event->round == ask->round && ask->is_out) {
        ask->is_out = 0;
        ask->is_settled = 1;
    }
}

static spisor_status decide_timer(const forebay_catalog *catalog, const forebay_catalog_event_argument *event,
                                  catalog_plan *plan, spisor_refusal *refusal) {
    const catalog_round *round = catalog->round;
    if (event->timer == FOREBAY_CATALOG_PERIOD) {
        if (event->round != 0) {
            return forebay_refuse_member(refusal, "round", ROUND_RULE);
        }
        decide_request(catalog, event, plan);
        return SPISOR_OK;
    }
    if (!is_started(round, event->round)) {
        return forebay_refuse_member(refusal, "round", ROUND_RULE);
    }
    plan->closes = event->round == round->id && !round->closed;
    return SPISOR_OK;
}

spisor_status routing_catalog_decide(const forebay_catalog *catalog, const forebay_catalog_event_argument *event,
                                     catalog_plan *plan, spisor_refusal *refusal) {
    memset(plan, 0, sizeof *plan);
    plan->now = event->now;
    switch (event->kind) {
    case FOREBAY_CATALOG_ANSWERED:
        return decide_answered(catalog->round, event, plan, refusal);
    case FOREBAY_CATALOG_TIMER:
        return decide_timer(catalog, event, plan, refusal);
    default:
        decide_request(catalog, event, plan);
        return SPISOR_OK;
    }
}
