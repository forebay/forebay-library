#include "anthropic_unsigned.h"

#include <string.h>

#include "spisor/allocation.h"

int anthropic_unsigned_copy(const anthropic_unsigned *from, size_t event_count, anthropic_unsigned *copy) {
    copy->count = from->count;
    copy->indexes = spisor_memory_allocate_zeroed(from->count + event_count + 1, sizeof *copy->indexes);
    if (copy->indexes != NULL && from->count > 0) {
        memcpy(copy->indexes, from->indexes, from->count * sizeof *copy->indexes);
    }
    return copy->indexes != NULL;
}

/** Takes the block out; 0 when it is none of them. */
static int take_out(anthropic_unsigned *blocks, uint64_t block) {
    for (size_t index = 0; index < blocks->count; index++) {
        if (blocks->indexes[index] == block) {
            blocks->indexes[index] = blocks->indexes[--blocks->count];
            return 1;
        }
    }
    return 0;
}

int anthropic_unsigned_ends(anthropic_unsigned *blocks, const forebay_ir_event *event) {
    int is_thinking = event->kind == FOREBAY_IR_EVENT_CONTENT_BLOCK_START && event->block_kind == FOREBAY_IR_BLOCK_THINKING;
    int is_signature = event->kind == FOREBAY_IR_EVENT_THINKING_SIGNATURE && event->signature != NULL && event->signature[0] != '\0';
    int is_end = event->kind == FOREBAY_IR_EVENT_CONTENT_BLOCK_STOP;
    int was_unsigned = (is_thinking || is_signature || is_end) && take_out(blocks, event->index);
    if (is_thinking) {
        blocks->indexes[blocks->count++] = event->index;
    }
    return is_end && was_unsigned;
}
