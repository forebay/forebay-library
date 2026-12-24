#ifndef FOREBAY_PUBLIC_RESPONSES_H
#define FOREBAY_PUBLIC_RESPONSES_H

/**
 * @file
 * forebay-library's `responses` service: a request in OpenAI's Responses format from the IR of forebay/ir.h, and the
 * whole and the streamed answer back into it, nothing of HTTP, URLs or keys. It asks such an API and does not serve one:
 * no operation reads a request of an application that speaks the format. It keeps no state but a stream's, held by the
 * handle the caller opens and releases. A size-prefixed struct is read only up to its `size`. Bytes the caller hands in
 * are borrowed for the call; what an answer or a refusal points at is the provider's until the release for its kind. An
 * answer the caller never filled, zeroed, is a release that does nothing.
 *
 * Nothing is stored by the vendor: every request says `store` false, so what the model thought must come back with the
 * next request, as the vendor wrote it. The item it is in reads as a thinking block whose `signature` is this service's
 * note, `$responses:` and the JSON `{"origin":...,"item":...}`: the item unchanged, its `encrypted_content` with it, and
 * who answered, in the caller's words. An application hands a signature back as it got it, and encode_request takes the
 * item out again when it is asked for the same origin; thinking of any other origin or service is left out, since no
 * other account or model can read it. A message whose `phase` the vendor names is preceded by an empty thinking block
 * holding that message's `id` and `phase` the same way, because the vendor asks for them back too.
 *
 * Reading is lenient: a member of the wrong type reads as absent, and an item or an event this service does not name is
 * skipped, those of tools the vendor runs itself among them, which no request asks for.
 */

#include <stddef.h>
#include <stdint.h>

#include "forebay/definition.h"
#include "forebay/ir.h"
#include "spisor/status.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * A request to write as a body, borrowed for the call, and `origin`, who is asked: a text that differs for each account,
 * model and address whose thinking the others cannot read, NULL to send none of it. `refused` are marks a body answered
 * as its `last_sealed` and the vendor then refused: sealed thinking up to the item of such a mark is left out, since what
 * came before it was refused with it. `takes_sampling` is 1 for a model known to take `temperature` and `top_p`, which are
 * else written beside an effort of `none` alone, as a model that thinks refuses them. First shape ends at
 * `takes_sampling`.
 */
typedef struct forebay_responses_encode_request_argument {
    uint32_t size;
    const forebay_ir_request *request;
    const char *origin;
    const uint64_t *refused;
    size_t refused_count;
    uint32_t takes_sampling;
} forebay_responses_encode_request_argument;

/**
 * A request body of UTF-8 JSON, `bytes` of `length` with a NUL after them, the provider's until release_body;
 * `left_out`, what the request held that the format has no place for, named for a user and joined by commas, NULL for
 * nothing; and `last_sealed`, the mark of the last item of sealed thinking the body gives back, 0 for none. First shape
 * ends at `last_sealed`.
 */
typedef struct forebay_responses_body_answer {
    uint32_t size;
    const uint8_t *bytes;
    size_t length;
    void *storage;
    const char *left_out;
    uint64_t last_sealed;
} forebay_responses_body_answer;

/**
 * A body to read: `bytes` of `length`, which may be NULL only when `length` is 0, and `origin`, who answered, as
 * encode_request takes it, NULL for thinking that is not to be given back. First shape ends at `origin`.
 */
typedef struct forebay_responses_body_argument {
    uint32_t size;
    const uint8_t *bytes;
    size_t length;
    const char *origin;
} forebay_responses_body_argument;

/** The response a body held, the provider's until release_response. First shape ends at `storage`. */
typedef struct forebay_responses_response_answer {
    uint32_t size;
    const forebay_ir_response *response;
    void *storage;
} forebay_responses_response_answer;

/**
 * A stream being read, SSE text to IR events, the provider's from stream_decoder_open until release_stream_decoder. It
 * is used by one thread at a time. A feed that answers anything but OK leaves it as it was before that feed, so the
 * same piece may be fed again.
 */
typedef struct forebay_responses_stream_decoder forebay_responses_stream_decoder;

/**
 * The next piece of a stream for `decoder`: `bytes` of `length`, which may be NULL only when `length` is 0, split
 * anywhere, and `origin` as forebay_responses_body_argument has it. Borrowed for the call. First shape ends at `origin`.
 */
typedef struct forebay_responses_stream_decode_argument {
    uint32_t size;
    forebay_responses_stream_decoder *decoder;
    const uint8_t *bytes;
    size_t length;
    const char *origin;
} forebay_responses_stream_decode_argument;

/** The events a feed completed, in order, the provider's until release_events. First shape ends at `storage`. */
typedef struct forebay_responses_events_answer {
    uint32_t size;
    const forebay_ir_event *events;
    size_t event_count;
    void *storage;
} forebay_responses_events_answer;

/**
 * The responses service. Every operation answers MALFORMED, before it allocates, for an argument or an answer absent
 * or short of its first shape, an answer that is not empty and `bytes` NULL beside a nonzero `length`; MALFORMED, with
 * the refusal saying what to repair, for a body that is not JSON this library can read, for a tool call whose
 * `arguments` are neither "" nor such JSON, except in a whole answer that was cut off, where a call that is not whole is
 * left out,
 * for a usage whose cached and written tokens are more than its input tokens, and for an IR that breaks the rule its
 * header states, and for the 4097th piece of content of one stream; and OUT_OF_MEMORY, with the answer empty. First
 * shape ends at `release_refusal`.
 *
 * @revision 1
 */
typedef struct forebay_responses_definition {
    uint32_t size;
    void *context;
    /**
     * An IR request to a body: `model`, `input`, `store` false, `stream`, and each of the others when the request has
     * it. The system blocks are the first item of `input`, a `developer` message, and a system turn between others is
     * one at its place. A tool result is a `function_call_output` of its text, or of its texts and images; a tool use a
     * `function_call`; the thinking of the same origin its item; an assistant's text a message, with the `id` and
     * `phase` its note holds; any other text and image an `input_text` and an `input_image`, a run of them one message.
     * A tool is a `function` that is not `strict`, since the vendor would else rewrite its schema. `any` is written as
     * `required`, the maximum as `max_output_tokens` and no less than 16, the least the format takes, the effort as
     * `reasoning.effort`, and the answer's schema as a `text.format` that is not strict. `reasoning.summary` is asked
     * for only when `shows_thinking` is 1. A `temperature` and a `top_p` of 1 are not written, being what counts without
     * them, and any other only beside an effort of `none` or for a model that `takes_sampling`. Anthropic's
     * `disable_parallel_tool_use` is `parallel_tool_calls` false. In place of content that cannot be sent stands a text
     * that tells the model so.
     *
     * `left_out` names what has no place: the thinking budget, `top_k`, stop sequences, the metadata, a tool result's
     * error mark, thinking of another origin, with nothing after it or refused, a tool only its own vendor can run, a
     * content of a kind this service does not know, and the request's members only another vendor has. Cache marks are
     * left out without a word: the vendor caches by itself.
     */
    spisor_status (*encode_request)(void *context, const forebay_responses_encode_request_argument *argument,
                                    forebay_responses_body_answer *answer, spisor_refusal *refusal);
    /**
     * A body to an IR response: a `reasoning` item a thinking block of its summary's texts, or its own, a blank line
     * between them; a message's `output_text` and `refusal` parts text blocks; a `function_call` a tool use block of its
     * `call_id`. The stop reason is `tool_use` with a tool call and `end_turn` without, `max_tokens` for an answer cut
     * at the maximum, `refusal` for one the vendor's filter cut, and `error` for any other that did not complete.
     * `cached_tokens` are cache reads and `cache_write_tokens` cache creation, both taken out of the input.
     */
    spisor_status (*decode_response)(void *context, const forebay_responses_body_argument *argument,
                                     forebay_responses_response_answer *answer, spisor_refusal *refusal);
    /**
     * A new, empty stream decoder.
     *
     * @param decoder the consumer's empty handle, freed by `release_stream_decoder`. Required.
     * @return OK; MALFORMED for a NULL `decoder` or one already holding a decoder.
     */
    spisor_status (*stream_decoder_open)(void *context, forebay_responses_stream_decoder **decoder,
                                         spisor_refusal *refusal);
    /**
     * Feeds a piece of SSE text and answers the IR events of the frames it completed. A block opens at an item's first
     * content and closes at the item's end, which also gives what no delta did, so the events carry what the whole
     * answer would. `response.completed` and `response.incomplete` close what is open and end the message with the stop
     * reason and usage decode_response gives; `response.failed` and `error` end the stream with an error event of the
     * vendor's `code` and `message`. Nothing after the end yields anything.
     */
    spisor_status (*stream_decode)(void *context, const forebay_responses_stream_decode_argument *argument,
                                   forebay_responses_events_answer *answer, spisor_refusal *refusal);
    /**
     * Feeds a last piece, possibly empty, then ends the stream: one that did not end by itself is an error event of type
     * `invalid_stream` naming the truncation.
     */
    spisor_status (*stream_decode_finish)(void *context, const forebay_responses_stream_decode_argument *argument,
                                          forebay_responses_events_answer *answer, spisor_refusal *refusal);
    void (*release_body)(void *context, forebay_responses_body_answer *answer);
    void (*release_response)(void *context, forebay_responses_response_answer *answer);
    void (*release_events)(void *context, forebay_responses_events_answer *answer);
    /** Frees a stream decoder, NULL doing nothing. */
    void (*release_stream_decoder)(void *context, forebay_responses_stream_decoder *decoder);
    void (*release_refusal)(void *context, spisor_refusal *refusal);
} forebay_responses_definition;

/** The static forebay_responses_definition, living until the library is unloaded. */
FOREBAY_DEFINITION_API const void *forebay_responses_definition_of(void);

#ifdef __cplusplus
}
#endif

#endif
