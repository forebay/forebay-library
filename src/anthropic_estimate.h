#ifndef ANTHROPIC_ESTIMATE_H
#define ANTHROPIC_ESTIMATE_H

#include "cJSON.h"

/** The input tokens the request takes at most, by the rules anthropic.h gives estimate_tokens. */
double anthropic_estimated_tokens(const cJSON *request);

#endif
