#include "unsigned_thinking.h"

#include <string.h>

#include "spisor/allocation.h"

int unsigned_thinking_copy(const unsigned_thinking *from, size_t event_count, unsigned_thinking *copy) {
    copy->count = from->count;
    copy->indexes = spisor_memory_allocate_zeroed(from->count + event_count + 1, sizeof *copy->indexes);
    if (copy->indexes != NULL && from->count > 0) {
        memcpy(copy->indexes, from->indexes, from->count * sizeof *copy->indexes);
    }
    return copy->indexes != NULL;
}

/** Takes the block out; 0 when it is none of them. */
static int take_out(unsigned_thinking *blocks, uint64_t block) {
    for (size_t index = 0; index < blocks->count; index++) {
        if (blocks->indexes[index] == block) {
            blocks->indexes[index] = blocks->indexes[--blocks->count];
            return 1;
        }
    }
    return 0;
}

int unsigned_thinking_mark_is_due(unsigned_thinking *blocks, const forebay_ir_event *event) {
    int is_start = event->kind == FOREBAY_IR_EVENT_CONTENT_BLOCK_START;
    int is_thinking = is_start && event->block_kind == FOREBAY_IR_BLOCK_THINKING;
    int is_whole = is_start && event->block_kind == FOREBAY_IR_BLOCK_UNKNOWN;
    int is_signature = event->kind == FOREBAY_IR_EVENT_THINKING_SIGNATURE && event->signature != NULL && event->signature[0] != '\0';
    int is_end = event->kind == FOREBAY_IR_EVENT_CONTENT_BLOCK_STOP;
    int was_unsigned = (is_start || is_signature || is_end) && take_out(blocks, event->index);
    if (is_thinking) {
        blocks->indexes[blocks->count++] = event->index;
    }
    return is_whole || (!is_start && was_unsigned);
}
