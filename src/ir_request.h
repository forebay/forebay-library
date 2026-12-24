#ifndef IR_REQUEST_H
#define IR_REQUEST_H

#include "forebay/ir.h"

/** The members of a request past its first shape, NULL or 0 for a request whose `size` ends before them. */

const char *ir_effort_of(const forebay_ir_request *request);

/** The answer's schema, NULL for none and for a value that is no record. */
const spisor_value *ir_output_schema_of(const forebay_ir_request *request);

int ir_shows_thinking(const forebay_ir_request *request);

/** Whether a thinking block is a service's own note, which only that service may send to a vendor. */
int ir_is_noted_thinking(const forebay_ir_block *block);

/** Whether a message is a system turn holding nothing, as Claude Code sends one to change the effort alone. */
int ir_is_empty_system_turn(const forebay_ir_message *message);

/** Whether nothing of a message can go to a vendor: an empty system turn, or thinking that is a note and no more. */
int ir_is_unsendable(const forebay_ir_message *message);

/** The member of Anthropic's `tool_choice` that asks for one tool call at a time. */
#define ANTHROPIC_ONE_CALL "disable_parallel_tool_use"

/** Whether an Anthropic request asked for one tool call at a time, which other formats have a member of their own for. */
int ir_wants_one_call_at_a_time(const forebay_ir_request *request);

#endif
