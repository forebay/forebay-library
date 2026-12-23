#ifndef ROUTING_HEADERS_H
#define ROUTING_HEADERS_H

#include "routing_support.h"

spisor_status routing_pass_through_call(const cJSON *argument, service_reply *reply);
spisor_status routing_reply_headers_call(const cJSON *argument, service_reply *reply);

/**
 * The string headers fit to forward across a connection of their own: the hop-by-hop set, every
 * `proxy-` name and every name the `connection` header lists are dropped, names compared ignoring
 * case. A body the caller rewrote also drops `content-encoding` and `content-length`.
 * Answers a new object, or NULL when memory runs out.
 */
cJSON *routing_end_to_end_headers(const cJSON *headers, int rewritten);

/**
 * Whether a header's value is the placeholder a client was handed: the whole `placeholder` authorization, or, in any header
 * but `authorization`, the key it carries too.
 */
int routing_is_placeholder(const char *name, const char *value, const char *placeholder);

#endif
