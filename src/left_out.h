#ifndef LEFT_OUT_H
#define LEFT_OUT_H

#include <stdint.h>

#include "byte_buffer.h"
#include "forebay/ir.h"
#include "spisor/status.h"

/** What a request held that a format has no place for, each name once, joined by commas. All zero is nothing. */
typedef struct left_out {
    byte_buffer names;
    int out_of_memory;
} left_out;

/** The members of a request a format may have no place for, joined with `|` for those it does write. */
typedef enum left_out_kept {
    LEFT_OUT_KEEPS_BUDGET = 1,
    LEFT_OUT_KEEPS_TOP_K = 2,
    LEFT_OUT_KEEPS_STOP_SEQUENCES = 4,
    LEFT_OUT_KEEPS_METADATA = 8,
    LEFT_OUT_KEEPS_OUTPUT_SCHEMA = 16,
    LEFT_OUT_KEEPS_ERROR_MARK = 32,
    /** One tool call at a time, read with ir_wants_one_call_at_a_time. */
    LEFT_OUT_KEEPS_ONE_CALL = 64,
    LEFT_OUT_KEEPS_ALL = 63
} left_out_kept;

/** The name of thinking that only another model or account can read. */
#define LEFT_OUT_THINKING "thinking of another model or account"

/** Adds `before` and `name` as one name, unless it is there. */
void left_out_add(left_out *list, const char *before, const char *name);

/**
 * Adds each member the request holds and `kept` does not name, a mark on a tool result among them, and those only the
 * service that read the request can write, which it keeps under its own `.extra` and `.outputConfigExtra` notes; the
 * notes that begin with `own_prefix`, such as `$openai.`, are the format's own. Thinking that is another service's note
 * is left out by every format.
 */
void left_out_add_members(left_out *list, const forebay_ir_request *request, uint32_t kept, const char *own_prefix);

/**
 * Ends the list, whose names it frees: `*text` a copy in `*storage`, NULL for none.
 *
 * @return 0 when memory ran out, `*storage` then still the caller's to release.
 */
int left_out_settle(left_out *list, void **storage, const char **text);

/** left_out_add_members in a list of its own, settled into `*storage` and `*text`; OK or OUT_OF_MEMORY. */
spisor_status left_out_tell(const forebay_ir_request *request, uint32_t kept, const char *own_prefix, void **storage,
                            const char **text);

#endif
