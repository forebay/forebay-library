#ifndef GEMINI_CODEC_H
#define GEMINI_CODEC_H

#include <stddef.h>
#include <stdint.h>

#include "body_read.h"
#include "cJSON.h"
#include "forebay/ir.h"
#include "gemini_keys.h"
#include "wire_reader.h"
#include "wire_refusal.h"
#include "wire_writer.h"

/**
 * The tool uses of a request, which name the tool results that answer them: each one's id, its name, and whether the
 * id was read from the name. Gemini pairs a result to its call by name, and by id only for parallel calls.
 */
typedef struct gemini_tool_names {
    const char **ids;
    const char **names;
    uint32_t *from_name;
    size_t count;
} gemini_tool_names;

/**
 * The ids a body's function calls and responses without one are given, in body order. A call gets the first
 * `<name>#<ordinal>` from 1 that no id of the body and no id given before spells; a response gets the id of the first
 * unanswered call of its name in the nearest model content before it, else a new one as a call does.
 */
typedef struct gemini_id_plan {
    const char **ids;
    size_t count;
    size_t next;
} gemini_id_plan;

/** The plan of every content of a request's `contents`, in the reader's storage; empty once memory has run out. */
void gemini_plan_request_ids(wire_reader *reader, const cJSON *contents, gemini_id_plan *plan);

/** The plan of one content, as a response's candidate holds. */
void gemini_plan_content_ids(wire_reader *reader, const cJSON *content, gemini_id_plan *plan);

/** The next planned id, NULL when the plan holds no more. */
const char *gemini_planned_id(gemini_id_plan *plan);

/** The name of the tool use whose id is `id`, NULL for none. */
const char *gemini_tool_name_of(const gemini_tool_names *names, const char *id);

/** Whether the tool use whose id is `id` had its id read from its name. */
int gemini_tool_id_is_from_name(const gemini_tool_names *names, const char *id);

/** A wire request, which is a JSON object, as an IR request in the reader's storage; NULL once memory has run out. */
const forebay_ir_request *gemini_decode_request(body_reading *reading, const cJSON *root);

/** A wire response as an IR response in the reader's storage; NULL once memory has run out. */
const forebay_ir_response *gemini_decode_response(body_reading *reading, const cJSON *root);

/**
 * The blocks of a `parts` list, the objects in it, `plan` (NULL for none) giving the ids of calls and responses without
 * one.
 *
 * @return 1 when `parts` is a list, else 0 with no blocks.
 */
int gemini_decode_parts(wire_reader *reader, const cJSON *parts, gemini_id_plan *plan, const forebay_ir_block **blocks,
                        size_t *count);

/** What a part is, by the member that says so, in the order the members are tried. */
typedef enum gemini_part_kind {
    GEMINI_PART_FUNCTION_CALL,
    GEMINI_PART_FUNCTION_RESPONSE,
    GEMINI_PART_INLINE_DATA,
    GEMINI_PART_FILE_DATA,
    GEMINI_PART_THOUGHT,
    GEMINI_PART_TEXT,
    GEMINI_PART_OTHER
} gemini_part_kind;

gemini_part_kind gemini_part_kind_of(const cJSON *part);

/** One part, an object, as a block, as gemini_decode_parts reads each. */
void gemini_decode_part(wire_reader *reader, const cJSON *part, gemini_id_plan *plan, forebay_ir_block *block);

/** The members of a part of `kind` its block does not read, as a record; NULL for none. */
const spisor_value *gemini_part_extra(wire_reader *reader, const cJSON *part, gemini_part_kind kind);

/**
 * The usage of a wire `usageMetadata`, its input the prompt tokens less the cached ones; NULL when it is no object,
 * and once memory has run out. `*refused` is set when the cached tokens are more than the prompt tokens.
 */
const forebay_ir_usage *gemini_decode_usage(wire_reader *reader, const cJSON *wire,
                                            const wire_refusal_reason **refused);

/** The wire `usageMetadata` of IR usage. NULL once the writer has failed. */
cJSON *gemini_encode_usage(wire_writer *writer, const forebay_ir_usage *usage);

/** The IR stop reason of a wire finish reason, static text. */
const char *gemini_stop_reason_to_ir(const char *finish_reason);

/** The wire finish reason of an IR stop reason, static text. */
const char *gemini_stop_reason_to_wire(const char *stop_reason);

/** The wire object of an IR request that ir_check_request accepted; NULL once the writer has failed. */
cJSON *gemini_encode_request_object(wire_writer *writer, const forebay_ir_request *request);

/** The wire object of an IR response that ir_check_response accepted; NULL once the writer has failed. */
cJSON *gemini_encode_response_object(wire_writer *writer, const forebay_ir_response *response);

/** The part of a block, its tool result named with `names` (NULL for none). NULL once the writer has failed. */
cJSON *gemini_encode_part(wire_writer *writer, const forebay_ir_block *block, const gemini_tool_names *names);

/** The parts of the blocks. NULL once the writer has failed. */
cJSON *gemini_encode_parts(wire_writer *writer, const forebay_ir_block *blocks, size_t count,
                           const gemini_tool_names *names);

/** Sets the members a part had besides its block's, kept in `$partExtraRaw` of `extensions`. */
void gemini_set_part_extra(wire_writer *writer, cJSON *part, const spisor_value *extensions);

#endif
