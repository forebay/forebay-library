#include "pages/state.h"

#include <stdarg.h>
#include <string.h>

#include "byte_buffer.h"
#include "spisor/allocation.h"

connector *state_connector(pages_state *pages, const char *id) {
    for (size_t index = 0; index < pages->known.count; index++) {
        if (strcmp(pages->known.connectors[index].id, id) == 0) {
            return &pages->known.connectors[index];
        }
    }
    return NULL;
}

void state_clear_notice(pages_state *pages) {
    spisor_memory_release(pages->notice);
    pages->notice = NULL;
    pages->is_short = 0;
}

void state_notice(pages_state *pages, char *text, sheet_role role) {
    state_clear_notice(pages);
    pages->notice = text;
    pages->notice_role = role;
    pages->is_short = text == NULL;
}

void known_free(known *known) {
    for (size_t index = 0; index < known->count; index++) {
        connector *each = &known->connectors[index];
        spisor_memory_release(each->id);
        cJSON_Delete(each->manifest);
        cJSON_Delete(each->listing);
        spisor_memory_release(each->failure);
        spisor_memory_release(each->said);
    }
    spisor_memory_release(known->connectors);
    cJSON_Delete(known->offered);
    spisor_memory_release(known->cache);
    spisor_memory_release(known->state);
    memset(known, 0, sizeof *known);
}

char *state_joined(const char *first, ...) {
    byte_buffer text = {0};
    va_list parts;
    int is_whole = 1;
    va_start(parts, first);
    for (const char *part = first; is_whole && part != NULL; part = va_arg(parts, const char *)) {
        is_whole = byte_buffer_append(&text, part, strlen(part));
    }
    va_end(parts);
    if (!is_whole || !byte_buffer_append(&text, "", 1)) {
        spisor_memory_release(text.bytes);
        return NULL;
    }
    return (char *)text.bytes;
}
