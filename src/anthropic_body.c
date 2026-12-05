#include "anthropic_operations.h"
#include "wire_body.h"

spisor_status anthropic_finish_body(const wire_writer *writer, cJSON *wire, forebay_anthropic_body_answer *answer,
                                    spisor_refusal *refusal) {
    wire_text text = {NULL, 0, NULL};
    spisor_status status = wire_body_text(writer, wire, &text, refusal);
    if (status == SPISOR_OK) {
        answer->bytes = text.bytes;
        answer->length = text.length;
        answer->storage = text.storage;
    }
    return status;
}

spisor_status anthropic_finish_reply(const wire_writer *writer, cJSON *wire, uint32_t status,
                                     forebay_anthropic_body_answer *answer, spisor_refusal *refusal) {
    spisor_status finished = anthropic_finish_body(writer, wire, answer, refusal);
    if (finished == SPISOR_OK) {
        anthropic_head_body(answer, status, ANTHROPIC_JSON);
    }
    return finished;
}
