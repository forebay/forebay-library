#ifndef ROUTING_KEPT_HEADERS_H
#define ROUTING_KEPT_HEADERS_H

#include "forebay/routing.h"

spisor_status routing_keep_headers(void *context, const forebay_keep_headers_argument *argument,
                                   forebay_keep_headers_answer *answer, spisor_refusal *refusal);
spisor_status routing_kept_headers(void *context, const forebay_kept_headers_argument *argument,
                                   forebay_kept_headers_answer *answer, spisor_refusal *refusal);
void routing_release_keep_headers_answer(void *context, forebay_keep_headers_answer *answer);
void routing_release_kept_headers_answer(void *context, forebay_kept_headers_answer *answer);

#endif
