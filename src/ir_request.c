#include "ir_request.h"

#include <string.h>

#include "anthropic_keys.h"
#include "spisor/definition.h"
#include "wire_writer.h"

const spisor_value *ir_output_schema_of(const forebay_ir_request *request) {
    const spisor_value *schema = request->output_schema;
    return schema != NULL && schema->kind == SPISOR_VALUE_RECORD ? schema : NULL;
}

int ir_is_noted_thinking(const forebay_ir_block *block) {
    return block->kind == FOREBAY_IR_BLOCK_THINKING && block->signature != NULL && block->signature[0] == '$';
}

int ir_is_empty_system_turn(const forebay_ir_message *message) {
    return message->content_count == 0 && strcmp(message->role, "system") == 0;
}

int ir_is_unsendable(const forebay_ir_message *message) {
    size_t noted = 0;
    for (size_t index = 0; index < message->content_count; index++) {
        noted += ir_is_noted_thinking(&message->content[index]) ? 1u : 0u;
    }
    return ir_is_empty_system_turn(message) || (noted > 0 && noted == message->content_count);
}

int ir_wants_one_call_at_a_time(const forebay_ir_request *request) {
    const spisor_value *extensions = request->tool_choice == NULL ? NULL : request->tool_choice->extensions;
    const spisor_value *extra = wire_extension_of(extensions, ANTHROPIC_EXTENSION_EXTRA);
    return wire_extension_flag_is_set(extra, ANTHROPIC_ONE_CALL);
}
