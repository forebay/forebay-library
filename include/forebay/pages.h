#ifndef FOREBAY_PUBLIC_PAGES_H
#define FOREBAY_PUBLIC_PAGES_H

/**
 * @file
 * forebay-library's service `forebay.pages.0`: the terminal pages every program with providers shows, drawn into a
 * terminal the program opened with `terminal.pages.0`. The program passes the pages whose names begin with `prefix` on to
 * the `terminal_program` answered here. Behind the prefix a name is one of
 *
 * - `providers`, what each connector reaches and how it stands, and the way to add one;
 * - `provider/<plugin>/<item>`, one of them, with what can be done to it;
 * - `accounts`, all of them in one list;
 * - `add`, what can be added;
 * - `pick/<question>`, one of all models on offer, told to `chooser`, `question` being the program's own word;
 *
 * and further ones these pages open by themselves.
 *
 * A size-prefixed struct is read only up to its `size`. Text handed in is NUL-terminated UTF-8, borrowed for the call.
 *
 * What is slow runs on threads of the service, so every call into the pages returns at once. What a user types as a secret
 * goes to its plugin's action alone and is overwritten once that action ended and the page is left. No page is handed it
 * back. Where the action says it as it was typed, with or without the spaces around it, it is taken out; one said shortened
 * or encoded is not recognised.
 */

#include <stddef.h>
#include <stdint.h>

#include "forebay/definition.h"
#include "runtime/environment.h"
#include "runtime/places.h"
#include "runtime/processes.h"
#include "runtime/ui.h"
#include "spisor/status.h"
#include "terminal/pages.h"

#ifdef __cplusplus
extern "C" {
#endif

/** One program's pages, from open until close. */
typedef struct forebay_pages_handle forebay_pages_handle;

/**
 * A model the user picked on the page `pick/<question>`. `id` is its full id, `<provider>:<model>`, which an application may
 * keep, since `forebay.flow.0` takes it for this provider's model whoever else comes to offer one of that name; `name` is what
 * a person is shown for it. `provider` and `model` are how a slot of the model map names it. First shape ends at `model`.
 */
typedef struct forebay_pages_choice {
    uint32_t size;
    const char *question;
    const char *id;
    const char *name;
    const char *provider;
    const char *model;
} forebay_pages_choice;

/** What the program does with a picked model, and with what is on offer. First shape ends at `changed`. */
typedef struct forebay_pages_chooser {
    uint32_t size;
    void *context;
    /**
     * The user picked the model. Called for each pick until one is answered OK, on the thread that draws, and never once
     * the page was left. It returns at once, and what `choice` holds lives until then.
     *
     * @return OK, and the page is left; any other status, and the page stays, saying that the choice was not taken.
     */
    spisor_status (*chosen)(void *context, const forebay_pages_choice *choice);
    /**
     * What `offers` answers is not what it answered before. Called from any thread, never after `close` returned, with
     * nothing held, so it may call `offers`, but it never calls `close`. NULL for a program that does not ask.
     *
     * @return OK; any other status is not acted on, since the next change is told all the same.
     */
    spisor_status (*changed)(void *context);
} forebay_pages_chooser;

/** One model on offer: its full id, what a person is shown for it, and the id its provider serves it by. */
typedef struct forebay_pages_model {
    const char *id;
    const char *name;
    const char *model;
} forebay_pages_model;

/**
 * What goes by one name in the model map, and its models when `has_said` is 1. While a connector has not said what it offers,
 * `has_said` is 0 and `name` is the connector's id, since the name its models go by comes with its answer.
 */
typedef struct forebay_pages_provider {
    const char *name;
    uint32_t has_said;
    const forebay_pages_model *models;
    size_t model_count;
} forebay_pages_provider;

/**
 * What the connectors that are on offer. `is_read` is 0 until it is known which are on. A model that is not among these is gone
 * only once `is_read` is 1 and every provider `has_said`. First shape ends at `storage`.
 */
typedef struct forebay_pages_offers_answer {
    uint32_t size;
    uint32_t is_read;
    const forebay_pages_provider *providers;
    size_t provider_count;
    void *storage;
} forebay_pages_offers_answer;

/**
 * The `writer` the terminal's `open` answered; the `prefix` of these pages' names, which may be empty; the user's
 * `environment`, NULL with a count of 0 for this process's own; and `host_id`, the program whose plugins are shown.
 * `plugin_pages` is the prefix of the program's pages for plugins, `plugins` and `plugin/<id>`, NULL when it has none, and
 * nothing then leads there. `chooser` is NULL for a program that never opens `pick/`. `ui`, `processes` and `places` are
 * `runtime`'s services. The writer, the chooser and the services must live until close. First shape ends at `places`.
 */
typedef struct forebay_pages_open_argument {
    uint32_t size;
    const terminal_writer *writer;
    const char *prefix;
    const runtime_variable *environment;
    size_t environment_count;
    const char *host_id;
    const char *plugin_pages;
    const forebay_pages_chooser *chooser;
    const runtime_ui_definition *ui;
    const runtime_processes_definition *processes;
    const runtime_places_definition *places;
} forebay_pages_open_argument;

/**
 * The pages service. First shape ends at `release_offers_answer`.
 *
 * @revision 1
 */
typedef struct forebay_pages_definition {
    uint32_t size;
    void *context;
    /**
     * Makes the pages, reading and starting nothing before the first of them is shown.
     *
     * @param program what the program passes these pages on to, living until close.
     * @return OK; MALFORMED for a member that is missing, short of its first shape or not as said above; OUT_OF_MEMORY.
     */
    spisor_status (*open)(void *context, const forebay_pages_open_argument *argument, forebay_pages_handle **pages,
                          const terminal_program **program, spisor_refusal *refusal);
    /**
     * Stops what still runs, waits for it and frees the pages. How an action ended that no page said yet is kept in the
     * state for this host's pages opened next, without anything its plugin said, and lost when that cannot be written. It is
     * called before the terminal's own close, outside every call into the pages. NULL does nothing.
     */
    void (*close)(void *context, forebay_pages_handle *pages);
    void (*release_refusal)(void *context, spisor_refusal *refusal);
    /**
     * What is on offer as it is known now, from any thread and at once: it waits for no connector. It begins to ask them when
     * no page did yet, and `changed` tells when they answered. A connector that is asked anew or fails keeps what it said.
     *
     * @return OK; MALFORMED without pages or for an answer that is not empty; OUT_OF_MEMORY.
     */
    spisor_status (*offers)(void *context, forebay_pages_handle *pages, forebay_pages_offers_answer *answer,
                            spisor_refusal *refusal);
    void (*release_offers_answer)(void *context, forebay_pages_offers_answer *answer);
} forebay_pages_definition;

/** The static forebay_pages_definition, living until the library is unloaded. */
FOREBAY_DEFINITION_API const void *forebay_pages_definition_of(void);

#ifdef __cplusplus
}
#endif

#endif
