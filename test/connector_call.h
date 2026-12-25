#ifndef FOREBAY_TEST_CONNECTOR_CALL_H
#define FOREBAY_TEST_CONNECTOR_CALL_H

#include "forebay/connector.h"
#include "spisor/definition.h"

/** `next` of a stream whose read no test ends by its token. */
static inline spisor_status connector_next(const forebay_connector_definition *connector, forebay_connector_stream *stream,
                                           forebay_connector_next_answer *answer) {
    forebay_connector_next_argument argument = SPISOR_INIT(forebay_connector_next_argument);
    return connector->next(connector->context, stream, &argument, answer);
}

#endif
