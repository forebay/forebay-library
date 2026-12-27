#ifndef ROUTING_KEPT_RECORD_H
#define ROUTING_KEPT_RECORD_H

#include "forebay/routing.h"
#include "store_document.h"

/**
 * @file
 * The file that keeps the headers a caller named: {format, door, login, headers: {<name>: {value, at}}}, all of one login, which
 * `door` and `login` tell from another and tell nobody (forebay_keep_headers_argument).
 */

store_document_status routing_kept_record_keep(const forebay_keep_headers_argument *argument);

/** The record's document to delete, whose entries routing_kept_record_entry reads. */
store_document_status routing_kept_record_read(const char *path, cJSON **document);

/** The entries of a document, by name. */
cJSON *routing_kept_record_entries(const cJSON *document);

/** The value an entry holds, with its time in *at, NULL for one that holds none. */
const char *routing_kept_record_value(const cJSON *entry, double *at);

#endif
