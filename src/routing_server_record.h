#ifndef ROUTING_SERVER_RECORD_H
#define ROUTING_SERVER_RECORD_H

#include "cJSON.h"

/**
 * @file
 * The file that keeps which provider last answered each model asked for by an id that names none (forebay_step_argument's
 * `served_file`): {format, served: {<model>: {provider, plugin?}}}, `plugin` what the host's plan calls a provider without a name.
 */

typedef enum routing_server_status {
    ROUTING_SERVER_READY,
    /** The file cannot be read, is cut short or cannot be written, or a newer version wrote it, which is left as it is. */
    ROUTING_SERVER_UNUSABLE,
    ROUTING_SERVER_OUT_OF_MEMORY
} routing_server_status;

/** Who served the model last in *server, {provider, plugin?} to free, NULL for nobody known. */
routing_server_status routing_server_read(const char *path, const char *model, cJSON **server);

/**
 * Notes that the provider served the model, `plugin` NULL for one without such an id, over the file's lock; a file that says so
 * already is not written, and one cut short is written anew.
 */
routing_server_status routing_server_keep(const char *path, const char *model, const char *provider, const char *plugin);

#endif
