#ifndef FOREBAY_PAGES_READING_H
#define FOREBAY_PAGES_READING_H

#include "pages/state.h"

/**
 * Reads the places and the plugins that are on, calling the services handed in, so `mutex` is not held. Fills the
 * empty `known`, or leaves it empty.
 *
 * @param failure why it could not, freed by the caller; NULL when memory ran out.
 * @return whether it read them.
 */
int reading_of(const pages_state *pages, known *known, char **failure);

/** Hands what the connectors in `from` listed on to those of the same id in `to`. */
void reading_keep_listings(known *from, known *to);

/** What a service refused with, as one text freed by the caller; NULL when memory runs out. */
char *reading_refusal(const spisor_refusal *refusal);

#endif
