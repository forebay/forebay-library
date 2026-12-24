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

/** The last item of `input` that was refused, NULL for none. */
static const cJSON *last_refused(const responses_asking *asking, const cJSON *input) {
    const cJSON *last = NULL;
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, input) {
        last = is_refused(asking, mark_of(item)) ? item : last;
    }
    return last;
}

void responses_leave_refused_out(responses_asking *asking, cJSON *input) {
    const cJSON *last = last_refused(asking, input);
    cJSON *item = input == NULL ? NULL : input->child;
    while (item != NULL) {
        cJSON *next = item->next;
        uint64_t mark = mark_of(item);
        int is_last = item == last;
        if (mark != 0 && last != NULL) {
            cJSON_Delete(cJSON_DetachItemViaPointer(input, item));
            left_out_add(&asking->left, "", "earlier thinking the vendor refused to read");
        } else if (mark != 0) {
            asking->last_sealed = mark;
        }
        last = is_last ? NULL : last;
        item = next;
    }
}
