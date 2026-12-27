#ifndef ROUTING_SERVER_RECORD_H
#define ROUTING_SERVER_RECORD_H

#include "store_document.h"

/**
 * @file
 * The file that keeps which provider last answered each model asked for by an id that names none (forebay_step_argument's
 * `served_file`): {format, served: {<model>: {provider, plugin?}}}, `plugin` what the host's plan calls a provider without a name.
 */

/** Who served the model last in *server, {provider, plugin?} to free, NULL for nobody known. */
store_document_status routing_server_read(const char *path, const char *model, cJSON **server);

/**
 * Notes that the provider served the model, `plugin` NULL for one without such an id. A file that says so already is only read; else
 * its lock is tried for a tenth of a second, since an answer waits for this, and one cut short is written anew.
 */
store_document_status routing_server_keep(const char *path, const char *model, const char *provider, const char *plugin);

#endif
