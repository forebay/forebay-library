#ifndef FOREBAY_PUBLIC_GEMINI_H
#define FOREBAY_PUBLIC_GEMINI_H

/**
 * @file
 * forebay-library's `gemini` service: the Gemini `generateContent` wire format to and from the IR of forebay/ir.h, the
 * bodies and the `streamGenerateContent` SSE stream and nothing of HTTP, URLs, keys or a provider's envelope around a
 * body. It keeps no state but a stream's, held by the handle the caller opens and releases. A size-prefixed struct is
 * read only up to its `size`; an array element has no size, and changes only with the declaration's version. Bytes the
 * caller hands in are borrowed for the call; what an answer or a refusal points at is the provider's until the release
 * for its kind. An answer the caller never filled, zeroed, is a release that does nothing.
 *
 * Reading is lenient as the wire format is: a member of the wrong type reads as absent, a number that is no count from
 * 0 to 2^53 reads as absent where a count is read, an item of a list that is no object is skipped, and every member
 * nothing consumed is kept, so writing the IR back restores it. Every key of an owner's `extensions` that begins with
 * `$` is a service's own note, this service's named `$gemini.<name>` (below, a note is called by its name, such as
 * `$partExtraRaw`), and only this service reads its notes. The wire members a reading does not consume, a member whose
 * key begins with `$` among them, are kept under the note `$gemini.extra`, which only this service writes back, so a
 * body another format reads never carries them. A written body holds no note, and every key a consumer put in
 * `extensions` without a `$` as it is. A member the wire left out is left out again: a note such as `$roleIsAbsent`
 * says so where the IR has to hold a value.
 *
 * A finish reason reads as an IR stop reason: `STOP` as `end_turn`, `MAX_TOKENS` as `max_tokens`, any other and none as
 * `error`, and a function call anywhere in the content as `tool_use` whatever the finish reason; it is written back the
 * other way, any other IR reason as `STOP`. Usage reads `candidatesTokenCount` as output, `cachedContentTokenCount` as
 * cache read input, `promptTokenCount` less the cached tokens as input, since the IR's input counts no cache read,
 * `thoughtsTokenCount` as reasoning and `totalTokenCount` as the total; every other member is kept in the usage's
 * `extensions`. It is written back the same way, `promptTokenCount` the input, the cache reads and the cache creation
 * together, each count only when present.
 */

#include <stddef.h>
#include <stdint.h>

#include "forebay/definition.h"
#include "forebay/ir.h"
#include "spisor/status.h"

#ifdef __cplusplus
extern "C" {
#endif

/** A body to read: `bytes` of `length`, which may be NULL only when `length` is 0. First shape ends at `length`. */
typedef struct forebay_gemini_body_argument {
    uint32_t size;
    const uint8_t *bytes;
    size_t length;
} forebay_gemini_body_argument;

/** The request a body held, the provider's until release_request. First shape ends at `storage`. */
typedef struct forebay_gemini_request_answer {
    uint32_t size;
    const forebay_ir_request *request;
    void *storage;
} forebay_gemini_request_answer;

/** A request to write as a body, borrowed for the call. First shape ends at `request`. */
typedef struct forebay_gemini_encode_request_argument {
    uint32_t size;
    const forebay_ir_request *request;
} forebay_gemini_encode_request_argument;

/** The response a body held, the provider's until release_response. First shape ends at `storage`. */
typedef struct forebay_gemini_response_answer {
    uint32_t size;
    const forebay_ir_response *response;
    void *storage;
} forebay_gemini_response_answer;

/** A response to write as a body, borrowed for the call. First shape ends at `response`. */
typedef struct forebay_gemini_encode_response_argument {
    uint32_t size;
    const forebay_ir_response *response;
} forebay_gemini_encode_response_argument;

/**
 * Bytes the service wrote, a body of UTF-8 JSON or a stream's SSE text, `bytes` of `length` with a NUL after them, the
 * provider's until release_body. Every operation that writes bytes answers this, so one release serves them all.
 * `left_out` is what a request held that the format has no place for, named for a user and joined by commas, NULL for
 * nothing and for any other bytes. First shape ends at `storage`.
 */
typedef struct forebay_gemini_body_answer {
    uint32_t size;
    const uint8_t *bytes;
    size_t length;
    void *storage;
    const char *left_out;
} forebay_gemini_body_answer;

/**
 * A stream being read, SSE text to IR events, the provider's from stream_decoder_open until release_stream_decoder. It
 * is used by one thread at a time. A feed that answers anything but OK leaves it as it was before that feed, so the
 * same piece may be fed again.
 */
typedef struct forebay_gemini_stream_decoder forebay_gemini_stream_decoder;

/**
 * A stream being written, IR events to SSE text, the provider's from stream_encoder_open until release_stream_encoder.
 * It is used by one thread at a time, and a feed that answers anything but OK leaves it as it was.
 */
typedef struct forebay_gemini_stream_encoder forebay_gemini_stream_encoder;

/**
 * The next piece of a stream for `decoder`: `bytes` of `length`, which may be NULL only when `length` is 0, split
 * anywhere, inside a line, a frame or a CRLF included. Borrowed for the call. First shape ends at `length`.
 */
typedef struct forebay_gemini_stream_decode_argument {
    uint32_t size;
    forebay_gemini_stream_decoder *decoder;
    const uint8_t *bytes;
    size_t length;
} forebay_gemini_stream_decode_argument;

/** The events a feed completed, in order, the provider's until release_events. First shape ends at `storage`. */
typedef struct forebay_gemini_events_answer {
    uint32_t size;
    const forebay_ir_event *events;
    size_t event_count;
    void *storage;
} forebay_gemini_events_answer;

/** The next events of a stream for `encoder`, borrowed for the call. First shape ends at `event_count`. */
typedef struct forebay_gemini_stream_encode_argument {
    uint32_t size;
    forebay_gemini_stream_encoder *encoder;
    const forebay_ir_event *events;
    size_t event_count;
} forebay_gemini_stream_encode_argument;

/**
 * The gemini service. Every operation answers MALFORMED, before it allocates, for an argument or an answer absent or
 * short of its first shape, an answer that is not empty and `bytes` NULL beside a nonzero `length`; MALFORMED, with the
 * refusal saying what to repair, for a body that is not JSON this library can read (a string holding a NUL, `\u0000`,
 * among it), for a usage whose cached tokens are more than its prompt tokens, for a stream's tool input that is not
 * JSON once its deltas are joined, and for an IR that breaks the rule its header states; and OUT_OF_MEMORY, with the
 * answer empty. A number that is not finite (`1e400`) reads as null. First shape ends at `release_refusal`.
 *
 * @revision 1
 */
typedef struct forebay_gemini_definition {
    uint32_t size;
    void *context;
    /**
     * A body to an IR request. `contents` are the messages, role `model` the IR's `assistant` and any other `user`, a
     * role that is neither kept in `$roleRaw` and an absent one noted; `systemInstruction`'s parts are `system`, its
     * other members kept in `$systemInstructionExtra`. A body whose members are spelled in snake_case
     * (`system_instruction`, `inline_data`, ...) reads as the camelCase one, `$snakeCase` noted; one holding a member
     * in both spellings is MALFORMED, naming it. A part is a block: `functionCall` a tool use (its id, when it has
     * none, the first `<name>#<ordinal>` from 1 that no id of the body and no id given before spells, noted
     * `$idFromName`), `functionResponse` a tool result of its id, or, noted alike, the id of the first unanswered call
     * of its name in the nearest model content before it, else a new one as a call's, its name kept in `$nameRaw` or
     * its absence in `$nameIsAbsent`, holding the text of a `{"result": text}` response, or the response written as
     * JSON with the response kept in `$responseRaw`; `inlineData` and `fileData` an image, `thought` true a thinking
     * block of its text and `thoughtSignature`, `text` a text block, and any other an unknown block of the part as it
     * is. A part's members its block does not read are kept in `$partExtraRaw`, and those of its `functionCall`,
     * `functionResponse`, `inlineData` or `fileData` in `$innerExtraRaw`. `tools`' function declarations are the tools,
     * a declaration's schema its `parameters`, noted `$parametersIsSchema`, or without them its `parametersJsonSchema`,
     * any other tool kept in `$toolsExtra`; a present `tools` holding a declaring entry or nothing else is the IR's
     * tools, an empty list among them; `toolConfig.functionCallingConfig` is the tool choice (`AUTO`, `NONE`, `ANY`,
     * and `ANY` of one allowed name the `tool` choice of that name, any other list of names kept in
     * `$allowedFunctionNames`; any other mode kept in `$modeRaw`); `generationConfig` gives the numbers, the stop
     * sequences and, from `thinkingConfig`, the thinking, off for a `thinkingBudget` of 0, an empty one noted
     * `$emptyGenerationConfig`; whatever of these the IR does not read is kept beside it, and how the tool entries
     * group the declarations in `$toolsLayout` when one entry of some declarations would not. `model` is read when the
     * body has one. A JSON root that is not an object reads as a request with model "".
     */
    spisor_status (*decode_request)(void *context, const forebay_gemini_body_argument *argument,
                                    forebay_gemini_request_answer *answer, spisor_refusal *refusal);
    /**
     * An IR request to a body, never naming the model, which Google's REST path names: `contents`, a tool's schema in
     * `parametersJsonSchema`, or in `parameters` with `$parametersIsSchema` set, a tool of a null schema with neither,
     * `systemInstruction` when the request has a
     * system or its body's had other members (its parts then empty), `tools` when the request has tools or other tool
     * entries, grouped as `$toolsLayout` grouped them when it places exactly the tools and the other entries (each item
     * a record of `other` or of a whole count of `declarations` from 0 to 2^53), else in one entry, `toolConfig`,
     * `generationConfig` when it holds anything or was empty, an effort as a `thinkingLevel` in place of any
     * budget, `none` and, without an effort, thinking that is off as a `thinkingBudget` of 0, then the
     * request's own extensions, every member spelled in snake_case when `$snakeCase` is set. A tool result is a
     * `functionResponse` named by its own `$nameRaw`, or with no name for `$nameIsAbsent`; one of another format is
     * named by the tool use of its id in the request, else by its id (all before its `#<ordinal>` for one read from a
     * name); an id read from a name is not written.
     */
    spisor_status (*encode_request)(void *context, const forebay_gemini_encode_request_argument *argument,
                                    forebay_gemini_body_answer *answer, spisor_refusal *refusal);
    /**
     * A body to an IR response from its first candidate: `responseId` the id, `modelVersion` the model, the candidate's
     * parts the blocks as a request's are read, and the stop reason. The finish reason as the wire wrote it
     * (`$finishReasonRaw`), a candidate index other than 0 (`$candidateIndexRaw`), the candidate's and its content's
     * other members (`$candidateExtra`, `$contentExtra`) and every later candidate (`$candidatesExtra`) are kept so
     * writing restores them, and what was absent is noted. A JSON root that is not an object reads as a response with
     * id and model "", stop reason "error" and nothing else.
     */
    spisor_status (*decode_response)(void *context, const forebay_gemini_body_argument *argument,
                                     forebay_gemini_response_answer *answer, spisor_refusal *refusal);
    /** An IR response to a body, restoring what decode_response kept. */
    spisor_status (*encode_response)(void *context, const forebay_gemini_encode_response_argument *argument,
                                     forebay_gemini_body_answer *answer, spisor_refusal *refusal);
    /**
     * A new, empty stream decoder.
     *
     * @param decoder the consumer's empty handle, freed by `release_stream_decoder`. Required.
     * @return OK; MALFORMED for a NULL `decoder` or one already holding a decoder.
     */
    spisor_status (*stream_decoder_open)(void *context, forebay_gemini_stream_decoder **decoder,
                                         spisor_refusal *refusal);
    /**
     * Feeds a piece of SSE text and answers the IR events of the frames it completed: a line ends at LF, one CR before
     * it dropped; a frame ends at a blank line and is its `data:` lines joined with LF; a comment, any other field,
     * `[DONE]`, a frame of no JSON object and an empty one yield nothing. The first frame that is not an error opens
     * the message (`message_start` of its `responseId` and `modelVersion`, role `assistant`). Each part of the first
     * candidate is read in order: text and thought text stream into a text or a thinking block, opened when the part's
     * kind changes, a thought signature into the thinking block; a function call is a whole tool use block, its
     * arguments one tool input delta (none for absent arguments), its id, when it has none, the first
     * `<name>#<ordinal>` from 1 that no call of the stream used before, noted `$idFromName`; an image or any other part is a block that arrives
     * whole. A part's other members ride in its event's `$partExtraRaw`. The usage of every frame is merged, member by
     * member, and a finish reason closes the open block and writes the message delta, its stop reason `tool_use` after
     * any function call, and the message stop. A part after the finish reason is an error event of type
     * `invalid_stream`, never a delta to a closed block. A frame holding an `error` object is an error event of its
     * `status` and `message`, its other members kept in `extensions`. MALFORMED when `decoder` is NULL, and, the
     * decoder left as it was, for a usage refused as a body's is.
     */
    spisor_status (*stream_decode)(void *context, const forebay_gemini_stream_decode_argument *argument,
                                   forebay_gemini_events_answer *answer, spisor_refusal *refusal);
    /**
     * Feeds a last piece, possibly empty, then ends the stream: an unterminated last line and a frame with no blank
     * line after it yield their events as a complete one would, and a stream that had no finish reason then yields an
     * error event of type `invalid_stream` naming the truncation; a stream that ended yields nothing more.
     */
    spisor_status (*stream_decode_finish)(void *context, const forebay_gemini_stream_decode_argument *argument,
                                          forebay_gemini_events_answer *answer, spisor_refusal *refusal);
    /**
     * A new stream encoder.
     *
     * @param encoder the consumer's empty handle, freed by `release_stream_encoder`. Required.
     * @return OK; MALFORMED for a NULL `encoder` or one already holding an encoder.
     */
    spisor_status (*stream_encoder_open)(void *context, forebay_gemini_stream_encoder **encoder,
                                         spisor_refusal *refusal);
    /**
     * The SSE text of the events, each a `data:` line and a blank line holding a chunk of the message start's
     * `responseId` and `modelVersion` whose first candidate holds one part: a text delta's text, a thinking delta's
     * thought, a thinking signature's thought signature, a whole block's part, and a tool use block's function call,
     * its arguments the tool input deltas of its block index joined, the empty object for none, written when its block
     * stops, so tool uses whose blocks are open at once each arrive whole; a message delta's chunk holds no part, the
     * finish reason and the usage, each count it lacks taken from the message start's usage; and an error's frame is
     * `{"error":...}` of its `message`, `status` and extensions. A message start and stop, a text or thinking block
     * start and stop write nothing. MALFORMED when `encoder` is NULL, for an event the header does not name, and for a
     * tool's joined input that is not JSON, at the message delta of an answer that ended well; in one that was cut off
     * such a call is left out.
     */
    spisor_status (*stream_encode)(void *context, const forebay_gemini_stream_encode_argument *argument,
                                   forebay_gemini_body_answer *answer, spisor_refusal *refusal);
    /** Writes the last events, possibly none, then ends the stream; a Gemini stream needs nothing after them. */
    spisor_status (*stream_encode_finish)(void *context, const forebay_gemini_stream_encode_argument *argument,
                                          forebay_gemini_body_answer *answer, spisor_refusal *refusal);
    void (*release_request)(void *context, forebay_gemini_request_answer *answer);
    void (*release_body)(void *context, forebay_gemini_body_answer *answer);
    void (*release_response)(void *context, forebay_gemini_response_answer *answer);
    void (*release_events)(void *context, forebay_gemini_events_answer *answer);
    /** Frees a stream decoder, NULL doing nothing. */
    void (*release_stream_decoder)(void *context, forebay_gemini_stream_decoder *decoder);
    /** Frees a stream encoder, NULL doing nothing. */
    void (*release_stream_encoder)(void *context, forebay_gemini_stream_encoder *encoder);
    void (*release_refusal)(void *context, spisor_refusal *refusal);
} forebay_gemini_definition;

/** The static forebay_gemini_definition, living until the library is unloaded. */
FOREBAY_DEFINITION_API const void *forebay_gemini_definition_of(void);

#ifdef __cplusplus
}
#endif

#endif
