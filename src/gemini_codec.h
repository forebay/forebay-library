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
 * How many function calls and function responses without an id of each name a reading has met, which number the ids
 * it gives them, `<name>#<ordinal>` from 1, so the k-th response of a name answers the k-th call of it.
 */
typedef struct gemini_ordinals {
    const char **names;
    uint64_t *calls;
    uint64_t *responses;
    size_t count;
    size_t capacity;
} gemini_ordinals;

/** Room for `capacity` names in the reader's storage, none met yet; memory running out leaves no room. */
void gemini_ordinals_begin(wire_reader *reader, gemini_ordinals *ordinals, size_t capacity);

/** How many parts every content of `contents` lists, the most names their function parts can bring. */
size_t gemini_part_total(const cJSON *contents);

/** The name of the tool use whose id is `id`, NULL for none. */
const char *gemini_tool_name_of(const gemini_tool_names *names, const char *id);

/** Whether the tool use whose id is `id` had its id read from its name. */
int gemini_tool_id_is_from_name(const gemini_tool_names *names, const char *id);

/** A wire request, which is a JSON object, as an IR request in the reader's storage; NULL once memory has run out. */
const forebay_ir_request *gemini_decode_request(body_reading *reading, const cJSON *root);

/** A wire response as an IR response in the reader's storage; NULL once memory has run out. */
const forebay_ir_response *gemini_decode_response(body_reading *reading, const cJSON *root);

/**
 * The blocks of a `parts` list, the objects in it, each read with `names` (NULL for none) naming a tool result whose
 * name its tool use does not give, and `ordinals` (NULL for none, every ordinal then 1) numbering ids read from names.
 *
 * @return 1 when `parts` is a list, else 0 with no blocks.
 */
int gemini_decode_parts(wire_reader *reader, const cJSON *parts, const gemini_tool_names *names,
                        gemini_ordinals *ordinals, const forebay_ir_block **blocks, size_t *count);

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
void gemini_decode_part(wire_reader *reader, const cJSON *part, const gemini_tool_names *names,
                        gemini_ordinals *ordinals, forebay_ir_block *block);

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
