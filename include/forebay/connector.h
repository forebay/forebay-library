#ifndef FOREBAY_PUBLIC_CONNECTOR_H
#define FOREBAY_PUBLIC_CONNECTOR_H

/**
 * @file
 * The connector contract: the definition a connector implements, the plugin that reaches a provider, so a proxy calls
 * every one the same way. forebay-library implements none: `library.json` publishes its description under the capability
 * `forebay.connector`, and a plugin providing that capability answers a forebay_connector_definition of its own. A
 * size-prefixed struct is read only up to its `size` and grows at its end; an array element has none and never changes, so
 * more about one arrives as a further array beside it. Text the caller hands in is NUL-terminated UTF-8 borrowed for the
 * call; what an answer or a refusal points at is the connector's until the release for its kind.
 */

#include <stddef.h>
#include <stdint.h>

#include "forebay/definition.h"
#include "forebay/ir.h"
#include "forebay/listing.h"
#include "forebay/pair.h"
#include "spisor/status.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * A streamed reply being read, the connector's from the handle answer that carried it until release_stream, apart
 * from that answer. It is read by one thread at a time.
 */
typedef struct forebay_connector_stream forebay_connector_stream;

/**
 * A request to serve and, of the client's headers, those the connector's `models` answer asks for, as the client sent them. A
 * consumer hands on no other, since a header may tell who the user is or which conversation this is. A header that carries a login
 * (`authorization`, `proxy-authorization`, `cookie`, and `x-api-key`, `x-goog-api-key` or any other a wire format names for a
 * key) and one that belongs to the connection, such as `host`, is never handed on, asked for or not. `account` is the provider's account to serve it on and no
 * other, one `accounts` listed; NULL leaves the pick to the connector. First shape ends at `account`.
 */
typedef struct forebay_connector_handle_argument {
    uint32_t size;
    const forebay_ir_request *request;
    const forebay_pair *headers;
    size_t header_count;
    /** Drawn at random by the consumer for each call, so two consumers of one connector never collide. */
    uint64_t token;
    const char *account;
} forebay_connector_handle_argument;

/** The call to end, by the token its handle argument carried. First shape ends at `token`. */
typedef struct forebay_connector_cancel_argument {
    uint32_t size;
    uint64_t token;
} forebay_connector_cancel_argument;

/** The `token` the stream's handle argument carried, by which `cancel_next` ends the read. First shape ends at `token`. */
typedef struct forebay_connector_next_argument {
    uint32_t size;
    uint64_t token;
} forebay_connector_next_argument;

/**
 * How a request was served. THROWN is a call that got no upstream response at all. Append-only: a published value keeps
 * its number. A consumer that does not know a kind takes the call for THROWN, so nothing it was answered is lost unsaid.
 */
typedef enum forebay_connector_handle_kind {
    FOREBAY_CONNECTOR_HANDLE_RESPONSE = 1,
    FOREBAY_CONNECTOR_HANDLE_FAILURE = 2,
    FOREBAY_CONNECTOR_HANDLE_STREAM = 3,
    FOREBAY_CONNECTOR_HANDLE_THROWN = 4
} forebay_connector_handle_kind;

/**
 * A whole `response`, the upstream's `failure`, a `stream` to read with `next`, or the `message` of a thrown call, as
 * `kind` says; the members of the other kinds are NULL. `account` is the account the request was served on or failed on, NULL when
 * none was, as when all of them are limited, and for a provider that has no accounts. A connector names it whenever the
 * provider refused it: a refusal without a name is taken for one by the connector's own notes, as of an account that was
 * removed, and no key is then told as refused. First shape ends at `account`.
 */
typedef struct forebay_connector_handle_answer {
    uint32_t size;
    /** A forebay_connector_handle_kind. */
    uint32_t kind;
    const forebay_ir_response *response;
    const forebay_ir_failure *failure;
    forebay_connector_stream *stream;
    const char *message;
    const char *account;
} forebay_connector_handle_answer;

/**
 * What a stream gave next. Append-only: a published value keeps its number. A consumer that does not know a kind takes the
 * stream for broken, as after FAILURE, so nothing it was answered is lost unsaid.
 */
typedef enum forebay_connector_next_kind {
    FOREBAY_CONNECTOR_NEXT_EVENT = 1,
    FOREBAY_CONNECTOR_NEXT_END = 2,
    FOREBAY_CONNECTOR_NEXT_FAILURE = 3
} forebay_connector_next_kind;

/**
 * The stream's next `event`, its end, or the `failure` message of a stream that broke, as `kind` says. What it points
 * at is the connector's until the next `next` on the same stream or release_stream. First shape ends at `failure`.
 */
typedef struct forebay_connector_next_answer {
    uint32_t size;
    /** A forebay_connector_next_kind. */
    uint32_t kind;
    const forebay_ir_event *event;
    const char *failure;
} forebay_connector_next_answer;

/**
 * What the connector offers: `provider`, the name its models go by in the model map, that of the provider or, for a connector
 * that reaches several, its own, without `:` and `/`, which part it from a model in an id; its models in catalog order, its ranking of their ids,
 * best first, when `has_ranking` is 1, and the id it names its default, NULL for none. `asked_headers` are the names, in
 * lower case, of the client's headers a request to it depends on, as of this answer: one the connector comes to need later is
 * handed on once the consumer asked again. First shape ends at `storage`.
 */
typedef struct forebay_connector_models_answer {
    uint32_t size;
    const char *provider;
    const forebay_catalog_model *models;
    size_t model_count;
    uint32_t has_ranking;
    const char *const *ranking;
    size_t ranking_count;
    const char *default_model;
    const char *const *asked_headers;
    size_t asked_header_count;
    void *storage;
} forebay_connector_models_answer;

/** The accounts that can serve `model`, as the catalog names it. First shape ends at `model`. */
typedef struct forebay_connector_accounts_argument {
    uint32_t size;
    const char *model;
} forebay_connector_accounts_argument;

/** The accounts in the order the user has them asked, none for a model it cannot serve and for one without accounts. First shape ends at `storage`. */
typedef struct forebay_connector_accounts_answer {
    uint32_t size;
    const forebay_provider_account *accounts;
    size_t count;
    void *storage;
} forebay_connector_accounts_answer;

/**
 * The connector contract. Every operation answers OK with its answer filled, MALFORMED for an argument or an answer
 * absent or short of its first shape, REFUSED with the refusal saying what to repair, or OUT_OF_MEMORY with the
 * answer empty; `next` takes no refusal, since a stream that broke is an answer of its own, so it answers only OK,
 * MALFORMED or OUT_OF_MEMORY, never REFUSED; `cancel` and `cancel_next` take a refusal they never fill and answer only OK
 * or MALFORMED.
 * First shape ends at `release_accounts_answer`.
 *
 * @revision 1
 */
typedef struct forebay_connector_definition {
    uint32_t size;
    void *context;
    /** The provider's catalog entry. @blocking it may ask its upstream. */
    spisor_status (*models)(void *context, forebay_connector_models_answer *answer, spisor_refusal *refusal);
    /** One request served; REFUSED only for a call the caller must repair. @blocking it waits for its upstream. */
    spisor_status (*handle)(void *context, const forebay_connector_handle_argument *argument,
                            forebay_connector_handle_answer *answer, spisor_refusal *refusal);
    /**
     * The next of a stream a handle answered; the argument is required. @blocking it waits for its upstream, until `cancel` or
     * `cancel_next` ends the call.
     */
    spisor_status (*next)(void *context, forebay_connector_stream *stream, const forebay_connector_next_argument *argument,
                          forebay_connector_next_answer *answer);
    /** Frees a stream no `next` runs on, NULL doing nothing, ending it upstream when it has not ended. */
    void (*release_stream)(void *context, forebay_connector_stream *stream);
    void (*release_models_answer)(void *context, forebay_connector_models_answer *answer);
    void (*release_handle_answer)(void *context, forebay_connector_handle_answer *answer);
    void (*release_refusal)(void *context, spisor_refusal *refusal);
    /**
     * Ends what the call with that token started: its upstream request, so that a running `handle` returns early with
     * an answer the consumer discards, and the stream it answered, so that a waiting `next` soon returns
     * NEXT_FAILURE, as every later one does once the events already received are handed out. The stream is still freed
     * by `release_stream`.
     *
     * A call's token is valid until its stream is released, or until `handle` returns when it answers none. After
     * that, and for a token the connector does not know, a cancel does nothing. It runs on any thread, also while
     * `handle` or `next` does, so an implementation guards its own token table, and it never waits for them. It
     * answers OK for every well-formed token and MALFORMED for an argument absent or short of its first shape, and the
     * rules of this contract never make it REFUSED.
     *
     * @cancels handle so a consumer that dies during a call leaves nobody working on its answer.
     */
    spisor_status (*cancel)(void *context, const forebay_connector_cancel_argument *argument, spisor_refusal *refusal);
    /**
     * What `cancel` does, for the same token and by the same rules; a connector may answer both with one function. It is an
     * operation of its own since a running call is ended by one that names it, and a dropped connection must end a read too.
     *
     * @cancels next so a consumer that dies while a model is silent leaves nobody working on its answer.
     */
    spisor_status (*cancel_next)(void *context, const forebay_connector_cancel_argument *argument, spisor_refusal *refusal);
    /** The accounts a request for a model may be served on, asked once one of them failed. It asks no upstream. */
    spisor_status (*accounts)(void *context, const forebay_connector_accounts_argument *argument,
                              forebay_connector_accounts_answer *answer, spisor_refusal *refusal);
    void (*release_accounts_answer)(void *context, forebay_connector_accounts_answer *answer);
} forebay_connector_definition;

#ifdef __cplusplus
}
#endif

#endif
