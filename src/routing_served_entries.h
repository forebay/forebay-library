#ifndef ROUTING_SERVED_ENTRIES_H
#define ROUTING_SERVED_ENTRIES_H

#include "forebay/routing.h"

/** Fills the `served_entries` of an answer whose other members are filled; 0 when memory runs out. */
int routing_fill_served_entries(const forebay_catalog *catalog, forebay_catalog_read_answer *answer);

#endif
