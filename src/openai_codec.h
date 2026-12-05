#ifndef OPENAI_CODEC_H
#define OPENAI_CODEC_H

#include <stddef.h>

#include "cJSON.h"
#include "forebay/ir.h"
#include "openai_keys.h"
#include "wire_reader.h"
#include "wire_writer.h"

/**
 * One read of a wire body into the reader's storage, and whether a tool call's `function.arguments` was text that is no
 * JSON this library can read, which the body is refused for.
 */
typedef struct openai_reading {
    wire_reader reader;
    int unreadable_arguments;
} openai_reading;

/** A wire request, which is a JSON object, as an IR request in the reader's storage; NULL once memory has run out. */
const forebay_ir_request *openai_decode_request(openai_reading *reading, const cJSON *root);

/** A wire response as an IR response in the reader's storage; NULL once memory has run out. */
const forebay_ir_response *openai_decode_response(openai_reading *reading, const cJSON *root);

/** How a message's `content` arrived, which writing restores. */
typedef enum openai_content_shape {
    OPENAI_CONTENT_PARTS,
    OPENAI_CONTENT_STRING,
    OPENAI_CONTENT_NULL
} openai_content_shape;

/** How many blocks a `content` reads as: 1 for a string, the objects of an array, else 0. */
size_t openai_content_block_count(const cJSON *content);

/**
 * Reads a `content` into the openai_content_block_count blocks at `blocks`: a string as one text block, an array's
 * objects as content parts.
 *
 * @return its shape: a string, null or absent, or anything else, which reads as parts.
 */
openai_content_shape openai_decode_content(wire_reader *reader, const cJSON *content, forebay_ir_block *blocks);

/**
 * The blocks of an assistant message: its `reasoning_content` as a thinking block, then its content, then its
 * `tool_calls` as tool use blocks.
 *
 * @return the content's shape.
 */
openai_content_shape openai_decode_message_blocks(openai_reading *reading, const cJSON *message,
                                                  const forebay_ir_block **blocks, size_t *count);

/** The usage of a wire `usage` member; NULL when it is no object, and once memory has run out. */
const forebay_ir_usage *openai_decode_usage(wire_reader *reader, const cJSON *wire);

/** The wire object of IR usage. NULL once the writer has failed. */
cJSON *openai_encode_usage(wire_writer *writer, const forebay_ir_usage *usage);

/** The IR stop reason of a wire finish reason, static text. */
const char *openai_stop_reason_to_ir(const char *finish_reason);

/** The wire finish reason of an IR stop reason, static text. */
const char *openai_stop_reason_to_wire(const char *stop_reason);

/** The wire object of an IR request that ir_check_request accepted; NULL once the writer has failed. */
cJSON *openai_encode_request_object(wire_writer *writer, const forebay_ir_request *request);

/** The wire object of an IR response that ir_check_response accepted; NULL once the writer has failed. */
cJSON *openai_encode_response_object(wire_writer *writer, const forebay_ir_response *response);

/** The content parts of IR blocks, a block with no content part shape left out. NULL once the writer has failed. */
cJSON *openai_encode_parts(wire_writer *writer, const forebay_ir_block *blocks, size_t count);

/**
 * Sets an assistant message's members from its blocks: the first thinking block's text as `reasoning_content`, the
 * other blocks but tool uses as `content`, and the tool uses as `tool_calls`. The content is null for
 * `null_when_empty` 1 when no block remains, a string for `as_string` 1 when it is one plain text block, and the parts
 * otherwise.
 */
void openai_set_assistant_members(wire_writer *writer, cJSON *message, const forebay_ir_block *blocks, size_t count,
                                  int as_string, int null_when_empty);

#endif
