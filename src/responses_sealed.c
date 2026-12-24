#include "responses_codec.h"
#include "wire_read.h"

#define SEALED "encrypted_content"
#define FIRST_HASH 14695981039346656037u
#define HASH_FACTOR 1099511628211u

/** The mark of an item's sealed thinking, by which it is known again; 0 for an item that holds none. */
static uint64_t mark_of(const cJSON *item) {
    const char *sealed = responses_is_type(item, "reasoning") ? wire_string(wire_member(item, SEALED)) : NULL;
    if (sealed == NULL || sealed[0] == '\0') {
        return 0;
    }
    uint64_t hash = FIRST_HASH;
    for (const char *at = sealed; *at != '\0'; at++) {
        hash = (hash ^ (uint8_t)*at) * HASH_FACTOR;
    }
    return hash == 0 ? 1 : hash;
}

static int is_refused(const responses_asking *asking, uint64_t mark) {
    for (size_t index = 0; mark != 0 && index < asking->refused_count; index++) {
        if (asking->refused[index] == mark) {
            return 1;
        }
    }
    return 0;
}

static int index_of(const cJSON *input, const cJSON *wanted) {
    int index = 0;
    for (const cJSON *item = input->child; item != NULL && item != wanted; item = item->next) {
        index++;
    }
    return index;
}

/** The last item of `input` that was refused, NULL for none. */
static const cJSON *last_refused(const responses_asking *asking, const cJSON *input) {
    const cJSON *last = NULL;
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, input) {
        last = is_refused(asking, mark_of(item)) ? item : last;
    }
    return last;
}

/** Puts a message for each text before the message, with its phase and without its id, and deletes it. */
static void send_without_id(wire_writer *writer, cJSON *input, cJSON *message) {
    const char *phase = wire_string(wire_member(message, "phase"));
    const cJSON *part = NULL;
    cJSON_ArrayForEach(part, wire_list(wire_member(message, "content"))) {
        cJSON *said = wire_new_object(writer);
        wire_set_text(writer, said, "type", "message");
        wire_set_text(writer, said, "role", "assistant");
        wire_set_text(writer, said, "phase", phase);
        wire_set_text(writer, said, "content", wire_string_or_empty(wire_member(part, "text")));
        if (writer->status != SPISOR_OK || !cJSON_InsertItemInArray(input, index_of(input, message), said)) {
            writer->status = writer->status == SPISOR_OK ? SPISOR_OUT_OF_MEMORY : writer->status;
            cJSON_Delete(said);
            return;
        }
    }
    cJSON_Delete(cJSON_DetachItemViaPointer(input, message));
}

void responses_leave_refused_out(responses_asking *asking, cJSON *input) {
    const cJSON *last = last_refused(asking, input);
    int is_without_thinking = last != NULL;
    cJSON *item = input == NULL ? NULL : input->child;
    while (item != NULL) {
        cJSON *next = item->next;
        uint64_t mark = mark_of(item);
        int is_last = item == last;
        if (mark != 0 && last != NULL) {
            cJSON_Delete(cJSON_DetachItemViaPointer(input, item));
            left_out_add(&asking->left, "", "earlier thinking the vendor refused to read");
        } else if (responses_is_type(item, "reasoning")) {
            asking->last_sealed = mark == 0 ? asking->last_sealed : mark;
            is_without_thinking = last != NULL;
        } else if (is_without_thinking && wire_member(item, "phase") != NULL) {
            send_without_id(asking->writer, input, item);
        }
        last = is_last ? NULL : last;
        item = next;
    }
}
