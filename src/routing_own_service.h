#ifndef ROUTING_OWN_SERVICE_H
#define ROUTING_OWN_SERVICE_H

#include "forebay/routing.h"
#include "routing_support.h"

/**
 * @file
 * The application's own service as a step carries it: {hasLogin, now, restUntil?, models, hasBody} (forebay_own_service),
 * NULL for a host that cannot send there. The login itself is read once, as this is built, and is no part of it.
 */

int routing_is_own_service(const forebay_own_service *service);

/** NULL when memory runs out. */
cJSON *routing_own_service_json(const forebay_own_service *service);

/** Whether the application sent a login of its own. */
int routing_own_has_login(const cJSON *own);

/** Until when the service is known to be limited, 0 for not. */
double routing_own_rest(const cJSON *own);

/** Whether an answer of the service with this status lets another target answer: limited, overloaded, away or a login it refuses. */
int routing_own_gives_way(int status);

#endif
