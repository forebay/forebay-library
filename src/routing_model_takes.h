#ifndef ROUTING_MODEL_TAKES_H
#define ROUTING_MODEL_TAKES_H

#include "forebay/routing.h"

/** Copies what `from` says a request to it may hold into `to`; 0 when memory runs out. */
int routing_copy_takes(void **storage, const forebay_catalog_model *from, forebay_catalog_model *to);

/** Leaves in `kept`, whose list is the caller's own, only what `other` takes too; not known when either is not. */
void routing_narrow_takes(forebay_catalog_model *kept, const forebay_catalog_model *other);

#endif
