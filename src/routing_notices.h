#ifndef ROUTING_NOTICES_H
#define ROUTING_NOTICES_H

#include "forebay/routing.h"

spisor_status routing_notices_open(void *context, forebay_notices **opened, spisor_refusal *refusal);
spisor_status routing_notice_due(void *context, const forebay_notice_due_argument *argument,
                                 forebay_notice_due_answer *answer, spisor_refusal *refusal);
void routing_release_notices(void *context, forebay_notices *notices);

#endif
