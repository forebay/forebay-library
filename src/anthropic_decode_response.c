#include "anthropic_decode.h"
#include "anthropic_stop_reason.h"
#include "wire_read.h"

/** $stopReasonRaw, $stopSequenceRaw, $typeRaw and $roleRaw. */
#define RESPONSE_TRANSLATOR_KEYS 4

static const char *const RESPONSE_CONSUMED[] = {"id",    "type",        "role",          "content",
                                                "model", "stop_reason", "stop_sequence", "usage"};

/** Records what the wire said that the IR cannot hold, so writing restores it; a stop reason of no string is null. */
static void put_raw_members(wire_reader *reader, const cJSON *root, wire_extension_list *extensions) {
    const cJSON *stop_reason = wire_member(root, "stop_reason");
    wire_extensions_put_json(reader, extensions, ANTHROPIC_EXTENSION_STOP_REASON_RAW,
                             wire_string(stop_reason) == NULL ? NULL : stop_reason);
    wire_extensions_put_json(reader, extensions, ANTHROPIC_EXTENSION_STOP_SEQUENCE_RAW,
                             wire_member(root, "stop_sequence"));
    wire_extensions_put_json(reader, extensions, ANTHROPIC_EXTENSION_TYPE_RAW,
                             wire_member(root, "type"));
    wire_extensions_put_json(reader, extensions, ANTHROPIC_EXTENSION_ROLE_RAW,
                             wire_member(root, "role"));
}

static void decode_members(wire_reader *reader, const cJSON *root, forebay_ir_response *response) {
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, RESPONSE_TRANSLATOR_KEYS, (size_t)cJSON_GetArraySize(root));
    response->id = wire_copy_text(reader, wire_string_or_empty(wire_member(root, "id")));
    response->model = wire_copy_text(reader, wire_string_or_empty(wire_member(root, "model")));
    anthropic_decode_blocks(reader, wire_member(root, "content"), &response->content,
                            &response->content_count);
    response->stop_reason =
        anthropic_stop_reason_to_ir(wire_string(wire_member(root, "stop_reason")));
    response->usage = anthropic_decode_usage(reader, wire_member(root, "usage"));
    put_raw_members(reader, root, &extensions);
    wire_extensions_put_unconsumed(reader, &extensions, root, WIRE_KEYS_OF(RESPONSE_CONSUMED));
    response->extensions = wire_extensions_finish(reader, &extensions);
}

const forebay_ir_response *anthropic_decode_response(wire_reader *reader, const cJSON *root) {
    forebay_ir_response *response = wire_take(reader, 1, sizeof *response);
    if (response == NULL) {
        return NULL;
    }
    response->size = (uint32_t)sizeof *response;
    response->id = "";
    response->model = "";
    response->stop_reason = ANTHROPIC_UNMAPPED_STOP_REASON;
    if (wire_map(root) != NULL) {
        decode_members(reader, root, response);
    }
    return reader->out_of_memory ? NULL : response;
}
