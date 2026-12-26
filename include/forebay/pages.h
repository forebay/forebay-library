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

/** What the program does with a picked model. First shape ends at `chosen`. */
typedef struct forebay_pages_chooser {
    uint32_t size;
    void *context;
    /**
     * The user picked `model` of `provider`, as a model map names both, on the page `pick/<question>`. Called for each
     * pick until one is answered OK, on the thread that draws, and never once the page was left. It returns at once.
     *
     * @return OK, and the page is left; any other status, and the page stays, saying that the choice was not taken.
     */
    spisor_status (*chosen)(void *context, const char *question, const char *provider, const char *model);
} forebay_pages_chooser;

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
 * The pages service. First shape ends at `release_refusal`.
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
     * Stops what still runs, waits for it and frees the pages. It is called before the terminal's own close, outside every
     * call into the pages. NULL does nothing.
     */
    void (*close)(void *context, forebay_pages_handle *pages);
    void (*release_refusal)(void *context, spisor_refusal *refusal);
} forebay_pages_definition;

/** The static forebay_pages_definition, living until the library is unloaded. */
FOREBAY_DEFINITION_API const void *forebay_pages_definition_of(void);

#ifdef __cplusplus
}
#endif

#endif
