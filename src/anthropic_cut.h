#ifndef ANTHROPIC_CUT_H
#define ANTHROPIC_CUT_H

#include "forebay/anthropic.h"

spisor_status anthropic_own_service_body(void *context, const forebay_anthropic_body_argument *argument,
                                         forebay_anthropic_own_body_answer *answer, spisor_refusal *refusal);
void anthropic_release_own_service_body(void *context, forebay_anthropic_own_body_answer *answer);

spisor_status anthropic_prompt_models(void *context, const forebay_anthropic_body_argument *argument,
                                      forebay_anthropic_prompt_models_answer *answer, spisor_refusal *refusal);
void anthropic_release_prompt_models(void *context, forebay_anthropic_prompt_models_answer *answer);

#endif
