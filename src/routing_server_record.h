#ifndef ROUTING_SERVER_RECORD_H
#define ROUTING_SERVER_RECORD_H

#include "forebay/routing.h"
#include "store_document.h"

/**
 * @file
 * The file that keeps which provider last answered each model asked for by an id that names none, which routing_servers.h holds in
 * memory: {format, served: {<model>: {provider, plugin?, at}}}, `plugin` what the host's plan calls a provider without a name and
 * `at` when it answered, in milliseconds since 1970 and up to a minute too early.
 */

/** {provider, plugin?, at, isUnread?} of a server a step learned; NULL when memory runs out. */
cJSON *routing_server_json(const forebay_server *learned);

/** Whether it was chosen by a step that did not know what the file says. */
int routing_server_is_unread(const cJSON *server);

/** Who served the model last as `served`, an object of them, says; NULL for nobody known. */
const cJSON *routing_server_of(const cJSON *served, const char *model);

/**
 * Has the file say each of `learned`, an object of servers that may be empty, but for what it knows better: another choice that is newer,
 * or any at all for one of an unread record. What is then settled leaves `learned`, and what stays in it could not be written. Answers
 * in *served all the file says, to free, NULL when that cannot be told. A file that says so already is only read; else its lock is tried
 * for a tenth of a second. One cut short is written anew for something learned, and otherwise UNUSABLE. `now` is in milliseconds since
 * 1970, and a time in the file more than ten minutes ahead of it, left by a clock that was set back, counts as unknown.
 */
store_document_status routing_server_keep(const char *path, double now, cJSON *learned, cJSON **served);

#endif
