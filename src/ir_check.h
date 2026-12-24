#ifndef IR_CHECK_H
#define IR_CHECK_H

#include "forebay/ir.h"
#include "spisor/status.h"

/** The first rule an IR value breaks, the member as the header names it and the rule as the member should hold. */
typedef struct ir_problem {
    const char *member;
    const char *rule;
} ir_problem;

/**
 * Whether an IR request keeps the rules of forebay/ir.h that writing it needs: the first shape reached, a required text
 * or value present, an array present beside a nonzero count, a block kind the header names and an unknown block's
 * `raw` a record. Every extensions record and every unknown block's `raw` is walked with spisor_value_check, so
 * nothing later reads an entry, key or text that is not there.
 *
 * @return OK; MALFORMED with `*problem` set; OUT_OF_MEMORY when the walk of a value tree cannot run.
 */
spisor_status ir_check_request(const forebay_ir_request *request, ir_problem *problem);

/**
 * Whether an IR response keeps the rules of forebay/ir.h that writing it needs, as ir_check_request does for a
 * request: `id`, `model` and `stop_reason` set, and the same walk of its blocks and `extensions`.
 */
spisor_status ir_check_response(const forebay_ir_response *response, ir_problem *problem);

/**
 * Whether IR events keep the rules of forebay/ir.h that writing them needs: present beside a nonzero count, a kind the
 * header names, a content block start's `block_kind` one of text, tool use or thinking, and every `extensions` record
 * walked with spisor_value_check.
 */
spisor_status ir_check_events(const forebay_ir_event *events, size_t count, ir_problem *problem);

/** Whether an event is of a kind this version writes; any other is passed over, as forebay/ir.h says of a newer one. */
int ir_is_known_event(const forebay_ir_event *event);

#endif
