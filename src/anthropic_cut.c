#include "anthropic_cut.h"

#include <stdlib.h>
#include <string.h>

#include "anthropic_marks.h"
#include "answer_storage.h"
#include "json_scan.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "told_line.h"
#include "wire_refusal.h"

#define BODY_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_body_argument, length)
#define ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_own_body_answer, storage)

/** The parts of a body to take out, in no order yet, and whether nothing may be, as the body cannot be read for sure. */
typedef struct body_cuts {
    const uint8_t *bytes;
    size_t length;
    json_span *spans;
    size_t count;
    size_t room;
    int is_in_doubt;
    int out_of_memory;
} body_cuts;

static int doubt(body_cuts *cuts) {
    cuts->is_in_doubt = 1;
    return 0;
}

static int add_cut(body_cuts *cuts, size_t start, size_t end) {
    if (cuts->count == cuts->room) {
        size_t room = cuts->room == 0 ? 16 : cuts->room * 2;
        json_span *grown = spisor_memory_reallocate(cuts->spans, room * sizeof *grown);
        if (grown == NULL) {
            cuts->out_of_memory = 1;
            return 0;
        }
        cuts->spans = grown;
        cuts->room = room;
    }
    cuts->spans[cuts->count++] = (json_span){start, end};
    return 1;
}

static json_scan scan_at(const body_cuts *cuts, json_span value) {
    return (json_scan){cuts->bytes, value.end, value.start};
}

static int is_kind(const body_cuts *cuts, json_span value, char first) {
    return value.end > value.start && cuts->bytes[value.start] == (uint8_t)first;
}

static int is_there(json_span value) {
    return value.end > value.start;
}

/**
 * Fills `members` with the values the record holds under `names`, an empty span for none; 0 with the cuts in doubt.
 *
 * @implNote A name written twice, or with an escape, is one another reader may take otherwise, so the record is not read.
 */
static int read_members(body_cuts *cuts, json_scan *scan, const char *const *names, size_t count, json_span *members) {
    json_items items;
    memset(members, 0, count * sizeof *members);
    if (!json_scan_open(scan, '{', &items)) {
        return doubt(cuts);
    }
    while (json_scan_next(scan, &items) && !items.is_over) {
        json_span name;
        json_span value;
        if (!json_scan_name(scan, &name) || !json_scan_value(scan, &value) || json_span_is_escaped(cuts->bytes, name)) {
            return doubt(cuts);
        }
        for (size_t index = 0; index < count; index++) {
            if (json_span_is(cuts->bytes, name, names[index])) {
                if (is_there(members[index])) {
                    return doubt(cuts);
                }
                members[index] = value;
            }
        }
    }
    return items.is_over || doubt(cuts);
}

static int is_marked(const body_cuts *cuts, json_span text) {
    size_t length = strlen(ANTHROPIC_SIGNATURE_MARK);
    return is_kind(cuts, text, '"') && text.end - text.start > length + 1 &&
           memcmp(cuts->bytes + text.start + 1, ANTHROPIC_SIGNATURE_MARK, length) == 0;
}

/** Whether the text begins as the line does that tells the user something before a model's answer. */
static int is_told_line(const body_cuts *cuts, json_span text) {
    size_t length = strlen(TOLD_LINE_START);
    return is_kind(cuts, text, '"') && text.end - text.start > length + 1 &&
           memcmp(cuts->bytes + text.start + 1, TOLD_LINE_START, length) == 0;
}

/**
 * Whether the block is none of the own service's: thinking it did not sign, or a line for the user; 0 also with the cuts in
 * doubt.
 */
static int is_foreign_block(body_cuts *cuts, json_span block) {
    static const char *const names[] = {"type", "signature", "data", "text"};
    json_span members[4];
    json_scan scan = scan_at(cuts, block);
    if (!is_kind(cuts, block, '{') || !read_members(cuts, &scan, names, 4, members)) {
        return 0;
    }
    json_span signature = members[1];
    if (json_span_is(cuts->bytes, members[0], "text")) {
        return is_told_line(cuts, members[3]);
    }
    if (json_span_is(cuts->bytes, members[0], "redacted_thinking")) {
        return is_marked(cuts, members[2]);
    }
    return json_span_is(cuts->bytes, members[0], "thinking") &&
           (!is_there(signature) || is_kind(cuts, signature, 'n') || json_span_is(cuts->bytes, signature, "") ||
            is_marked(cuts, signature));
}

/** Whether an element of a list is to be taken out whole; it may add cuts inside one that stays. */
typedef int (*element_test)(body_cuts *cuts, json_span element);

/**
 * Cuts the elements of the list that pass test, each with the comma that then parts nothing; answers whether none is left,
 * the list then uncut.
 */
static int cut_elements(body_cuts *cuts, json_span list, element_test test) {
    json_scan scan = scan_at(cuts, list);
    json_items items;
    json_span element;
    json_span run = {0, 0};
    size_t kept_end = 0;
    if (!json_scan_open(&scan, '[', &items)) {
        return doubt(cuts);
    }
    while (json_scan_next(&scan, &items) && !items.is_over) {
        if (!json_scan_value(&scan, &element)) {
            return doubt(cuts);
        }
        if (test(cuts, element)) {
            run = is_there(run) ? (json_span){run.start, element.end} : element;
        } else {
            if (is_there(run) && !add_cut(cuts, run.start, element.start)) {
                return 0;
            }
            run = (json_span){0, 0};
            kept_end = element.end;
        }
    }
    if (is_there(run) && kept_end > 0) {
        (void)add_cut(cuts, kept_end, run.end);
    }
    return is_there(run) && kept_end == 0;
}

/** Whether the message held nothing but foreign blocks; what it held of them beside others is cut. */
static int is_foreign_message(body_cuts *cuts, json_span message) {
    static const char *const names[] = {"role", "content"};
    json_span members[2];
    json_scan scan = scan_at(cuts, message);
    return is_kind(cuts, message, '{') && read_members(cuts, &scan, names, 2, members) &&
           json_span_is(cuts->bytes, members[0], "assistant") && is_kind(cuts, members[1], '[') &&
           cut_elements(cuts, members[1], is_foreign_block);
}

static int compare_starts(const void *left, const void *right) {
    size_t first = ((const json_span *)left)->start;
    size_t second = ((const json_span *)right)->start;
    return first < second ? -1 : first > second;
}

/** Finds what to take out of the body, none for one in doubt or without a message left. */
static void find_cuts(body_cuts *cuts) {
    static const char *const names[] = {"messages"};
    json_span messages;
    json_scan scan = {cuts->bytes, cuts->length, 0};
    int is_empty = 0;
    if (read_members(cuts, &scan, names, 1, &messages) && json_scan_is_done(&scan) && is_kind(cuts, messages, '[')) {
        is_empty = cut_elements(cuts, messages, is_foreign_message);
    }
    if (cuts->is_in_doubt || is_empty || !json_scan_is_done(&scan)) {
        cuts->count = 0;
    }
    if (cuts->count > 1) {
        qsort(cuts->spans, cuts->count, sizeof *cuts->spans, compare_starts);
    }
}

/** Fills the answer with the body without the cuts; 0 when memory runs out. */
static int fill_without(const body_cuts *cuts, forebay_anthropic_own_body_answer *answer) {
    uint8_t *left = forebay_storage_allocate(&answer->storage, cuts->length + 1);
    size_t from = 0;
    size_t length = 0;
    if (left == NULL) {
        return 0;
    }
    for (size_t index = 0; index <= cuts->count; index++) {
        size_t to = index < cuts->count ? cuts->spans[index].start : cuts->length;
        memcpy(left + length, cuts->bytes + from, to - from);
        length += to - from;
        from = index < cuts->count ? cuts->spans[index].end : cuts->length;
    }
    left[length] = 0;
    answer->is_cut = 1;
    answer->bytes = left;
    answer->length = length;
    return 1;
}

static int is_body(const forebay_anthropic_body_argument *argument) {
    return argument != NULL && spisor_has_shape(argument->size, BODY_SHAPE);
}

spisor_status anthropic_own_service_body(void *context, const forebay_anthropic_body_argument *argument,
                                         forebay_anthropic_own_body_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (!is_body(argument) || !SPISOR_IS_EMPTY_COUNTED_ANSWER(answer, ANSWER_SHAPE, answer->length)) {
        return spisor_refuse_shape(refusal, "anthropic's own_service_body");
    }
    if (argument->bytes == NULL && argument->length > 0) {
        return wire_refuse_bytes(refusal);
    }
    body_cuts cuts = {argument->bytes, argument->length, NULL, 0, 0, 0, 0};
    if (argument->length > 0) {
        find_cuts(&cuts);
    }
    int is_filled = !cuts.out_of_memory && (cuts.count == 0 || fill_without(&cuts, answer));
    spisor_memory_release(cuts.spans);
    return is_filled ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}

void anthropic_release_own_service_body(void *context, forebay_anthropic_own_body_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, ANSWER_SHAPE)) {
        forebay_storage_release(answer->storage);
        SPISOR_CLEAR_ANSWER(answer, ANSWER_SHAPE);
    }
}
