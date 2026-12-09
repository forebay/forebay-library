#include "body_read.h"

#include "answer_storage.h"
#include "spisor/definition.h"
#include "naula/json.h"

static spisor_status refuse_not_json(spisor_refusal *refusal) {
    static const char detail[] =
        "the body is not JSON this library can read: it must be UTF-8 JSON text "
        "in which no string holds a NUL (\\u0000)";
    return spisor_refuse_as(refusal, SPISOR_MALFORMED, detail, "send a JSON body without a NUL in any string");
}

spisor_status body_read(const uint8_t *bytes, size_t length, body_reader read, const char *extra_key,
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
    body_reading reading = {{&chain, 0, extra_key}, NULL};
    const void *decoded = read(&reading, root);
    cJSON_Delete(root);
    if (decoded == NULL || reading.refused != NULL) {
        forebay_storage_release(chain);
        return decoded == NULL ? SPISOR_OUT_OF_MEMORY : wire_refuse_reason(refusal, reading.refused);
    }
    *result = decoded;
    *storage = chain;
    return SPISOR_OK;
}
