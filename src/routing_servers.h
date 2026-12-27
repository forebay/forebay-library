#ifndef ROUTING_SERVERS_H
#define ROUTING_SERVERS_H

#include "cJSON.h"
#include "forebay/routing.h"

/**
 * @file
 * Who served each model last, in memory: what steps learned since it was last kept, and behind that what the file said when it was
 * last read. Only keep_servers touches the file.
 */

/**
 * Adds to `call`, as `servedBefore`, who served the model last, unless nobody is known, and as `isRecordUnread` that the file was never
 * read; 0 when memory runs out.
 */
int routing_servers_tell(forebay_servers *servers, const char *model, cJSON *call);

/**
 * Takes in what a step learned, unless that step did not know what the file says and one that did was here before; 0, the record as it
 * was, when memory runs out.
 */
int routing_servers_learn(forebay_servers *servers, const forebay_server *learned);

spisor_status routing_servers_open(void *context, forebay_servers **opened, spisor_refusal *refusal);
spisor_status routing_keep_servers(void *context, const forebay_keep_servers_argument *argument, forebay_keep_servers_answer *answer,
                                   spisor_refusal *refusal);
void routing_release_keep_servers_answer(void *context, forebay_keep_servers_answer *answer);
void routing_release_servers(void *context, forebay_servers *servers);

#endif
