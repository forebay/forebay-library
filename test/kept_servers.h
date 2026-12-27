#ifndef KEPT_SERVERS_H
#define KEPT_SERVERS_H

#include "support.h"

#include "forebay/routing.h"
#include "spisor/definition.h"

#include <stdio.h>

/**
 * @file
 * A host's record of who served each model last, over a file: opened and read as at a host's start, kept as after a request.
 */

/** The time a record is kept at. */
static double kept_servers_now = 1000000000.0;

static const forebay_routing_definition *kept_servers_routing(void) {
    return forebay_routing_definition_of();
}

/** Keeps the record, and leaves in `unkept` why it could not, empty when nothing went wrong. */
static void keep_servers_in(forebay_servers *servers, const char *file, char *unkept, size_t size) {
    forebay_keep_servers_argument argument = SPISOR_INIT(forebay_keep_servers_argument);
    forebay_keep_servers_answer answer = SPISOR_INIT(forebay_keep_servers_answer);
    argument.servers = servers;
    argument.record_file = file;
    argument.now = kept_servers_now;
    if (kept_servers_routing()->keep_servers(NULL, &argument, &answer, NULL) != SPISOR_OK) {
        support_fail("keep_servers", "it was refused");
    }
    snprintf(unkept, size, "%s", answer.unkept == NULL ? "" : answer.unkept);
    kept_servers_routing()->release_keep_servers_answer(NULL, &answer);
}

/** The record of a host that starts over the file, NULL for no file. */
static forebay_servers *servers_from(const char *file) {
    forebay_servers *servers = NULL;
    char unkept[1024];
    if (file == NULL) {
        return NULL;
    }
    if (kept_servers_routing()->servers_open(NULL, &servers, NULL) != SPISOR_OK) {
        support_fail("servers_open", "it was refused");
        return NULL;
    }
    keep_servers_in(servers, file, unkept, sizeof unkept);
    return servers;
}

#endif
