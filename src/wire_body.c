#include "wire_body.h"

#include <string.h>

#include "answer_storage.h"
#include "spisor/allocation.h"
#include "spisor/json_write.h"
#include "wire_refusal.h"

int wire_text_copy(const uint8_t *bytes, size_t length, wire_text *text) {
    void *storage = NULL;
    uint8_t *copy = forebay_storage_allocate(&storage, length + 1);
    if (copy == NULL) {
        return 0;
    }
    if (length > 0) {
        memcpy(copy, bytes, length);
    }
    text->bytes = copy;
    text->length = length;
    text->storage = storage;
    return 1;
}

spisor_status wire_body_text(const wire_writer *writer, cJSON *wire, wire_text *text, spisor_refusal *refusal) {
    if (writer->status != SPISOR_OK) {
        cJSON_Delete(wire);
        if (writer->status != SPISOR_MALFORMED) {
            return writer->status;
        }
        ir_problem problem;
        wire_writer_problem(writer, &problem);
        return ir_refuse_problem(refusal, &problem);
    }
    char *json = spisor_json_stringify(wire);
    cJSON_Delete(wire);
    int copied = json != NULL && wire_text_copy((const uint8_t *)json, strlen(json), text);
    spisor_memory_release(json);
    return copied ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}
