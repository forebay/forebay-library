#include "left_out.h"

#include <string.h>

#include "answer_storage.h"
#include "ir_request.h"
#include "spisor/allocation.h"

static const char SEPARATOR[] = ", ";
static const char EXTRA_NOTE[] = ".extra";
static const char OUTPUT_CONFIG_NOTE[] = ".outputConfigExtra";

/** Whether `held` of `length` is `before` and `name` together. */
static int is_name(const char *held, size_t length, const char *before, const char *name) {
    size_t before_length = strlen(before);
    return length == before_length + strlen(name) && memcmp(held, before, before_length) == 0 &&
           memcmp(held + before_length, name, length - before_length) == 0;
}

static int is_listed(const left_out *list, const char *before, const char *name) {
    const char *at = (const char *)list->names.bytes;
    const char *end = at == NULL ? NULL : at + list->names.length;
    while (at != NULL && at < end) {
        const char *next = at;
        while (next < end && *next != ',') {
            next++;
        }
        if (is_name(at, (size_t)(next - at), before, name)) {
            return 1;
        }
        at = next == end ? end : next + sizeof SEPARATOR - 1;
    }
    return 0;
}

void left_out_add(left_out *list, const char *before, const char *name) {
    if (list->out_of_memory || is_listed(list, before, name)) {
        return;
    }
    list->out_of_memory =
        (list->names.length > 0 && !byte_buffer_append(&list->names, SEPARATOR, sizeof SEPARATOR - 1)) ||
        !byte_buffer_append(&list->names, before, strlen(before)) ||
        !byte_buffer_append(&list->names, name, strlen(name));
}

static int ends_with(const spisor_entry *entry, const char *suffix) {
    size_t length = strlen(suffix);
    return entry->key_length >= length && memcmp(entry->key + entry->key_length - length, suffix, length) == 0;
}

/** Adds the record's keys, `kept` left out of them, NULL for none. */
static void add_keys(left_out *list, const spisor_value *record, const char *before, const char *kept) {
    for (size_t index = 0; record->kind == SPISOR_VALUE_RECORD && index < record->count; index++) {
        if (kept == NULL || strcmp(record->entries[index].key, kept) != 0) {
            left_out_add(list, before, record->entries[index].key);
        }
    }
}

/** Adds the members other services kept of the wire they read, whose extensions these are. */
static void add_foreign(left_out *list, const spisor_value *extensions, const char *own_prefix, const char *kept) {
    for (size_t index = 0; extensions != NULL && extensions->kind == SPISOR_VALUE_RECORD && index < extensions->count;
         index++) {
        const spisor_entry *entry = &extensions->entries[index];
        if (entry->key[0] != '$' || strncmp(entry->key, own_prefix, strlen(own_prefix)) == 0) {
            continue;
        }
        if (ends_with(entry, EXTRA_NOTE)) {
            add_keys(list, &entry->value, "", kept);
        } else if (ends_with(entry, OUTPUT_CONFIG_NOTE)) {
            add_keys(list, &entry->value, "output_config.", kept);
        }
    }
}

/** Whether a thinking block is a note of a service other than the one whose notes begin with `own_prefix`. */
static int is_foreign_note(const forebay_ir_block *block, const char *own_prefix) {
    size_t name_length = strlen(own_prefix) - 1;
    return ir_is_noted_thinking(block) && strncmp(block->signature, own_prefix, name_length) != 0;
}

static int holds_foreign_note(const forebay_ir_request *request, const char *own_prefix) {
    for (size_t message = 0; message < request->message_count; message++) {
        for (size_t block = 0; block < request->messages[message].content_count; block++) {
            if (is_foreign_note(&request->messages[message].content[block], own_prefix)) {
                return 1;
            }
        }
    }
    return 0;
}

static int marks_an_error(const forebay_ir_request *request) {
    for (size_t message = 0; message < request->message_count; message++) {
        for (size_t block = 0; block < request->messages[message].content_count; block++) {
            const forebay_ir_block *held = &request->messages[message].content[block];
            if (held->kind == FOREBAY_IR_BLOCK_TOOL_RESULT && held->has_is_error && held->is_error) {
                return 1;
            }
        }
    }
    return 0;
}

void left_out_add_members(left_out *list, const forebay_ir_request *request, uint32_t kept, const char *own_prefix) {
    const forebay_ir_thinking *thinking = request->thinking;
    const spisor_value *metadata = request->metadata;
    const struct {
        uint32_t keeps;
        int is_held;
        const char *name;
    } members[] = {
        {LEFT_OUT_KEEPS_BUDGET, thinking != NULL && thinking->enabled && thinking->has_budget_tokens, "thinking budget"},
        {LEFT_OUT_KEEPS_TOP_K, request->has_top_k != 0, "top_k"},
        {LEFT_OUT_KEEPS_STOP_SEQUENCES, request->has_stop_sequences && request->stop_sequence_count > 0,
         "stop sequences"},
        {LEFT_OUT_KEEPS_METADATA, metadata != NULL && metadata->kind != SPISOR_VALUE_NULL, "metadata"},
        {LEFT_OUT_KEEPS_OUTPUT_SCHEMA, ir_output_schema_of(request) != NULL, "the schema of the answer"},
        {LEFT_OUT_KEEPS_ERROR_MARK, marks_an_error(request), "the error mark of a tool result"},
    };
    for (size_t index = 0; index < sizeof members / sizeof members[0]; index++) {
        if (members[index].is_held && (kept & members[index].keeps) == 0) {
            left_out_add(list, "", members[index].name);
        }
    }
    if (holds_foreign_note(request, own_prefix)) {
        left_out_add(list, "", LEFT_OUT_THINKING);
    }
    add_foreign(list, request->extensions, own_prefix, NULL);
    if (request->tool_choice != NULL) {
        add_foreign(list, request->tool_choice->extensions, own_prefix,
                    (kept & LEFT_OUT_KEEPS_ONE_CALL) != 0 ? ANTHROPIC_ONE_CALL : NULL);
    }
}

int left_out_settle(left_out *list, void **storage, const char **text) {
    int settled = !list->out_of_memory && (list->names.length == 0 || byte_buffer_append(&list->names, "", 1));
    settled = settled && (list->names.length == 0 ||
                          forebay_storage_text(storage, (const char *)list->names.bytes, text));
    spisor_memory_release(list->names.bytes);
    *list = (left_out){{NULL, 0, 0}, 0};
    return settled;
}

spisor_status left_out_tell(const forebay_ir_request *request, uint32_t kept, const char *own_prefix, void **storage,
                            const char **text) {
    left_out list = {{NULL, 0, 0}, 0};
    left_out_add_members(&list, request, kept, own_prefix);
    return left_out_settle(&list, storage, text) ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}
