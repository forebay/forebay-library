#ifndef GEMINI_SNAKE_CASE_H
#define GEMINI_SNAKE_CASE_H

#include "cJSON.h"
#include "wire_refusal.h"

/** What a respelling of a body did. */
typedef enum gemini_respelling {
    GEMINI_RESPELLED_NOTHING,
    GEMINI_RESPELLED,
    GEMINI_RESPELLING_BOTH_SPELLINGS,
    GEMINI_RESPELLING_OUT_OF_MEMORY
} gemini_respelling;

/**
 * Respells every member the service reads from its snake_case spelling (`system_instruction`, `inline_data`, ...) to
 * its camelCase one, leaving the values a client or a schema owns (`args`, `response`, `parameters`) as they are. An
 * object holding a member in both spellings stops it, `*both` then the refusal naming that member.
 */
gemini_respelling gemini_respell_to_camel_case(cJSON *body, const wire_refusal_reason **both);

/** Respells every member the service writes from its camelCase spelling to its snake_case one, as the other above. */
gemini_respelling gemini_respell_to_snake_case(cJSON *body, const wire_refusal_reason **both);

#endif
