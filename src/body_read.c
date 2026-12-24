#include "body_read.h"

#include <string.h>

#include "answer_storage.h"
#include "spisor/definition.h"
#include "naula/json.h"

static spisor_status refuse_not_json(spisor_refusal *refusal) {
    static const char detail[] =
        "the body is not JSON this library can read: it must be UTF-8 JSON text "
        "in which no string holds a NUL (\\u0000)";
    return spisor_refuse_as(refusal, SPISOR_MALFORMED, detail, "send a JSON body without a NUL in any string");
}

/** Parses the bytes and reads them with `read` into the reading, whose storage is not set yet. */
static spisor_status read_into(const uint8_t *bytes, size_t length, body_reader read, body_reading *reading,
                               const void **result, void **storage, spisor_refusal *refusal) {
    if (bytes == NULL && length > 0) {
        return wire_refuse_bytes(refusal);
    }
    static const uint8_t no_bytes[1] = {0};
    cJSON *root = NULL;
    const char *reason = NULL;
    int out_of_memory = naula_json_parse_keeping_last_value(bytes == NULL ? no_bytes : bytes, length, &root,
                                                            &reason) == NAULA_OUT_OF_MEMORY;
    if (root == NULL) {
        return out_of_memory ? SPISOR_OUT_OF_MEMORY : refuse_not_json(refusal);
    }
    void *chain = NULL;
    reading->reader.storage = &chain;
    const void *decoded = read(reading, root);
    cJSON_Delete(root);
    if (decoded == NULL || reading->refused != NULL) {
        forebay_storage_release(chain);
        return decoded == NULL ? SPISOR_OUT_OF_MEMORY : wire_refuse_reason(refusal, reading->refused);
    }
    *result = decoded;
    *storage = chain;
    return SPISOR_OK;
}

spisor_status body_read(const uint8_t *bytes, size_t length, body_reader read, const char *extra_key,
                        const void **result, void **storage, spisor_refusal *refusal) {
    body_reading reading = {{NULL, 0, extra_key}, NULL, NULL};
    return read_into(bytes, length, read, &reading, result, storage, refusal);
}

spisor_status body_read_of(const uint8_t *bytes, size_t length, body_reader read, const char *origin,
                           const void **result, void **storage, spisor_refusal *refusal) {
    body_reading reading = {{NULL, 0, NULL}, NULL, origin};
    return read_into(bytes, length, read, &reading, result, storage, refusal);
}

int body_text_is_json(body_reading *reading, const char *text) {
    cJSON *parsed = NULL;
    const char *reason = NULL;
    reading->reader.out_of_memory |= naula_json_parse_keeping_last_value((const uint8_t *)text, strlen(text), &parsed,
                                                                         &reason) == NAULA_OUT_OF_MEMORY;
    int is_json = parsed != NULL;
    cJSON_Delete(parsed);
    return is_json;
}

const spisor_value *body_read_arguments(body_reading *reading, const char *arguments,
                                        const wire_refusal_reason *unreadable) {
    if (arguments[0] == '\0') {
        spisor_value *empty = wire_take(&reading->reader, 1, sizeof *empty);
        if (empty != NULL) {
            empty->kind = SPISOR_VALUE_RECORD;
        }
        return empty;
    }
    cJSON *parsed = NULL;
    const char *reason = NULL;
    int out_of_memory = naula_json_parse_keeping_last_value((const uint8_t *)arguments, strlen(arguments), &parsed,
                                                            &reason) == NAULA_OUT_OF_MEMORY;
    if (parsed == NULL) {
        reading->reader.out_of_memory |= out_of_memory;
        if (!out_of_memory) {
            reading->refused = unreadable;
        }
        return NULL;
    }
    const spisor_value *input = wire_copy_value(&reading->reader, parsed);
    cJSON_Delete(parsed);
    return input;
}
