#ifndef WIRE_REFUSAL_H
#define WIRE_REFUSAL_H

#include "ir_check.h"
#include "spisor/status.h"
#include "wire_writer.h"

/** Why a body that is JSON is refused, as its refusal says it, static text. */
typedef struct wire_refusal_reason {
    const char *detail;
    const char *fix;
} wire_refusal_reason;

/** The MALFORMED refusal of a reason. */
spisor_status wire_refuse_reason(spisor_refusal *refusal, const wire_refusal_reason *reason);

/** The MALFORMED refusal of the first rule an IR value breaks. */
spisor_status ir_refuse_problem(spisor_refusal *refusal, const ir_problem *problem);

/** The problem of a writer that failed MALFORMED: the value tree it names is not well formed. */
void wire_writer_problem(const wire_writer *writer, ir_problem *problem);

/** The MALFORMED refusal of bytes NULL beside a length that is not 0. */
spisor_status wire_refuse_bytes(spisor_refusal *refusal);

#endif
