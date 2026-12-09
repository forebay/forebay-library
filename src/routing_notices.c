#include "routing_notices.h"

#include <string.h>

#include "definition_support.h"
#include "spisor/allocation.h"
#include "thread_lock.h"

#define DUE_SHAPE SPISOR_SHAPE_THROUGH(forebay_notice_due_argument, now)
#define DUE_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_notice_due_answer, due)
#define WINDOW_MILLISECONDS 60000.0
#define MOST_RECORDED 256

/** One kind and model the ledger showed, and when it last did. */
typedef struct recorded_notice {
    uint32_t kind;
    char *model;
    double shown_at;
} recorded_notice;

struct forebay_notices {
    thread_lock lock;
    recorded_notice recorded[MOST_RECORDED];
    size_t count;
};

spisor_status routing_notices_open(void *context, forebay_notices **opened, spisor_refusal *refusal) {
    (void)context;
    if (opened == NULL || *opened != NULL) {
        return spisor_refuse_shape(refusal, "routing's notices_open");
    }
    forebay_notices *notices = spisor_memory_allocate_zeroed(1, sizeof *notices);
    if (notices == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    if (!thread_lock_start(&notices->lock)) {
        spisor_memory_release(notices);
        return SPISOR_OUT_OF_MEMORY;
    }
    *opened = notices;
    return SPISOR_OK;
}

void routing_release_notices(void *context, forebay_notices *notices) {
    (void)context;
    if (notices == NULL) {
        return;
    }
    for (size_t index = 0; index < notices->count; index++) {
        spisor_memory_release(notices->recorded[index].model);
    }
    thread_lock_end(&notices->lock);
    spisor_memory_release(notices);
}

static recorded_notice *recorded_for(forebay_notices *notices, uint32_t kind, const char *model) {
    for (size_t index = 0; index < notices->count; index++) {
        recorded_notice *recorded = &notices->recorded[index];
        if (recorded->kind == kind && strcmp(recorded->model, model) == 0) {
            return recorded;
        }
    }
    return NULL;
}

static int is_within_window(const recorded_notice *recorded, double now) {
    return now - recorded->shown_at < WINDOW_MILLISECONDS;
}

static void forget_at(forebay_notices *notices, size_t index) {
    spisor_memory_release(notices->recorded[index].model);
    notices->count--;
    notices->recorded[index] = notices->recorded[notices->count];
}

static size_t forget_outside_window(forebay_notices *notices, double now) {
    size_t forgotten = 0;
    size_t index = 0;
    while (index < notices->count) {
        if (is_within_window(&notices->recorded[index], now)) {
            index++;
        } else {
            forget_at(notices, index);
            forgotten++;
        }
    }
    return forgotten;
}

static void forget_earliest(forebay_notices *notices) {
    size_t earliest = 0;
    for (size_t index = 1; index < notices->count; index++) {
        if (notices->recorded[index].shown_at < notices->recorded[earliest].shown_at) {
            earliest = index;
        }
    }
    forget_at(notices, earliest);
}

static void make_room(forebay_notices *notices, double now) {
    if (notices->count == MOST_RECORDED && forget_outside_window(notices, now) == 0) {
        forget_earliest(notices);
    }
}

/** Records a kind and model not yet recorded; 0, the ledger unchanged, when memory runs out. */
static int record_new(forebay_notices *notices, uint32_t kind, const char *model, double now) {
    char *kept = spisor_memory_duplicate_text(model);
    if (kept == NULL) {
        return 0;
    }
    make_room(notices, now);
    recorded_notice *recorded = &notices->recorded[notices->count++];
    recorded->kind = kind;
    recorded->model = kept;
    recorded->shown_at = now;
    return 1;
}

static spisor_status decide_due(forebay_notices *notices, const forebay_notice_due_argument *argument,
                                forebay_notice_due_answer *answer) {
    recorded_notice *recorded = recorded_for(notices, argument->kind, argument->model);
    if (recorded != NULL) {
        if (is_within_window(recorded, argument->now)) {
            return SPISOR_OK;
        }
        recorded->shown_at = argument->now;
    } else if (!record_new(notices, argument->kind, argument->model, argument->now)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    answer->due = 1;
    return SPISOR_OK;
}

static int is_notice_kind(uint32_t kind) {
    return kind >= FOREBAY_NOTICE_MODEL_SWITCHED && kind <= FOREBAY_NOTICE_RATE_LIMITED;
}

spisor_status routing_notice_due(void *context, const forebay_notice_due_argument *argument,
                                 forebay_notice_due_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (answer == NULL || !spisor_has_shape(answer->size, DUE_ANSWER_SHAPE)) {
        return spisor_refuse_shape(refusal, "routing's notice_due");
    }
    answer->due = 0;
    if (argument == NULL || !spisor_has_shape(argument->size, DUE_SHAPE)) {
        return spisor_refuse_shape(refusal, "routing's notice_due");
    }
    if (argument->notices == NULL || argument->model == NULL || !is_notice_kind(argument->kind) ||
        !forebay_is_finite(argument->now)) {
        return forebay_refuse_member(refusal, "notices, kind, model or now",
                                     "a ledger notices_open answered, a forebay_notice_kind, a model and a finite now");
    }
    thread_lock_take(&argument->notices->lock);
    spisor_status status = decide_due(argument->notices, argument, answer);
    thread_lock_give(&argument->notices->lock);
    return status;
}
