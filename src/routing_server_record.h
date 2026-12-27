#ifndef ROUTING_SERVER_RECORD_H
#define ROUTING_SERVER_RECORD_H

#include "store_document.h"

/**
 * @file
 * The file that keeps which provider last answered each model asked for by an id that names none, which routing_servers.h holds in
 * memory: {format, served: {<model>: {provider, plugin?}}}, `plugin` what the host's plan calls a provider without a name.
 */

/** {provider, plugin?}, `plugin` NULL for one without such an id; NULL when memory runs out. */
cJSON *routing_server_json(const char *provider, const char *plugin);

/** Who served the model last as `served`, an object of them, says; NULL for nobody known. */
const cJSON *routing_server_of(const cJSON *served, const char *model);

/**
 * Has the file say each of `learned`, an object of servers that may be empty, and answers in *served all it then says, to free, NULL
 * when that cannot be told. A file that says so already is only read; else its lock is tried for a tenth of a second. One cut short
 * is written anew for something learned, and otherwise UNUSABLE.
 */
store_document_status routing_server_keep(const char *path, const cJSON *learned, cJSON **served);

#endif
