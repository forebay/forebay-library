#include "pages/flow.h"

#include <string.h>

#include "byte_buffer.h"
#include "definition_support.h"
#include "pages/declared.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"

static void release_overwritten(char *text) {
    if (text != NULL) {
        spisor_overwrite(text, strlen(text));
        spisor_memory_release(text);
    }
}

static void clear_given(flow_given *given) {
    spisor_memory_release(given->name);
    release_overwritten(given->text);
    forebay_delete_overwritten(given->value);
    memset(given, 0, sizeof *given);
}

void flow_free(pages_flow *flow) {
    if (flow == NULL) {
        return;
    }
    for (size_t index = 0; index < flow->given_count; index++) {
        clear_given(&flow->given[index]);
    }
    spisor_memory_release(flow->given);
    spisor_memory_release(flow->plugin);
    cJSON_Delete(flow->action);
    cJSON_Delete(flow->item);
    cJSON_Delete(flow->picked);
    forebay_delete_overwritten(flow->asked);
    spisor_memory_release(flow->taken);
    spisor_memory_release(flow->reach);
    spisor_memory_release(flow->approved);
    spisor_memory_release(flow->problem);
    spisor_memory_release(flow);
}

const flow_given *flow_given_for(const pages_flow *flow, const char *name) {
    for (size_t index = 0; index < flow->given_count; index++) {
        if (strcmp(flow->given[index].name, name) == 0) {
            return &flow->given[index];
        }
    }
    return NULL;
}

static void take_back(pages_flow *flow, const char *name) {
    for (size_t index = 0; index < flow->given_count; index++) {
        if (strcmp(flow->given[index].name, name) == 0) {
            clear_given(&flow->given[index]);
            flow->given[index] = flow->given[--flow->given_count];
            return;
        }
    }
}

static int is_secret(const pages_flow *flow, const char *name) {
    const cJSON *inputs = cJSON_GetObjectItemCaseSensitive(flow->action, "inputs");
    const char *type = declared_text(cJSON_GetObjectItemCaseSensitive(inputs, name), "type");
    return type != NULL && strcmp(type, "secret") == 0;
}

int flow_put(pages_flow *flow, const char *name, const char *text, const cJSON *value) {
    flow_given *grown = spisor_memory_reallocate(flow->given, (flow->given_count + 1) * sizeof *grown);
    if (grown == NULL) {
        return 0;
    }
    flow->given = grown;
    flow_given added = {spisor_memory_duplicate_text(name), text == NULL ? NULL : spisor_memory_duplicate_text(text),
                        value == NULL ? NULL : cJSON_Duplicate(value, 1), is_secret(flow, name)};
    if (added.name == NULL || (added.text == NULL && added.value == NULL)) {
        clear_given(&added);
        return 0;
    }
    take_back(flow, name);
    flow->given[flow->given_count++] = added;
    return 1;
}

int flow_give(pages_flow *flow, const char *name, const char *text) {
    const cJSON *inputs = cJSON_GetObjectItemCaseSensitive(flow->action, "inputs");
    const cJSON *input = cJSON_GetObjectItemCaseSensitive(inputs, name);
    if (input == NULL || !flow_asks(flow, input)) {
        return 1;
    }
    if (text[0] == '\0') {
        take_back(flow, name);
        return 1;
    }
    int is_kept = flow_put(flow, name, text, NULL);
    flow->has_lost |= !is_kept;
    return is_kept;
}

cJSON *flow_input(const pages_flow *flow) {
    cJSON *input = cJSON_CreateObject();
    int is_whole = input != NULL;
    for (size_t index = 0; is_whole && index < flow->given_count; index++) {
        const flow_given *given = &flow->given[index];
        cJSON *value = given->value != NULL ? cJSON_Duplicate(given->value, 1) : cJSON_CreateString(given->text);
        is_whole = value != NULL && cJSON_AddItemToObject(input, given->name, value);
        if (!is_whole) {
            forebay_delete_overwritten(value);
        }
    }
    if (!is_whole) {
        forebay_delete_overwritten(input);
        return NULL;
    }
    return input;
}

/** The secret that stands at `at`, the longest where several begin there; NULL for none. */
static const flow_given *secret_at(const pages_flow *flow, const char *at) {
    const flow_given *longest = NULL;
    for (size_t index = 0; index < flow->given_count; index++) {
        const flow_given *given = &flow->given[index];
        if (given->is_secret && given->text != NULL && strncmp(at, given->text, strlen(given->text)) == 0 &&
            (longest == NULL || strlen(given->text) > strlen(longest->text))) {
            longest = given;
        }
    }
    return longest;
}

static int append(byte_buffer *kept, const char *text) {
    return byte_buffer_append(kept, text, strlen(text));
}

char *flow_without_secrets(const pages_flow *flow, const char *text) {
    byte_buffer kept = {0};
    int is_whole = 1;
    while (is_whole && *text != '\0') {
        const flow_given *secret = secret_at(flow, text);
        if (secret == NULL) {
            is_whole = byte_buffer_append(&kept, text++, 1);
            continue;
        }
        is_whole = append(&kept, "<") && append(&kept, secret->name) && append(&kept, ">");
        text += strlen(secret->text);
    }
    if (!is_whole || !byte_buffer_append(&kept, "", 1)) {
        spisor_memory_release(kept.bytes);
        return NULL;
    }
    return (char *)kept.bytes;
}
