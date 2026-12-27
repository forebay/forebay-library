#ifndef FOREBAY_PAGES_OFFERING_H
#define FOREBAY_PAGES_OFFERING_H

#include "forebay/pages.h"
#include "pages/state.h"

/** @file What the connectors offer, as the program is answered it. */

/** Fills the empty answer with what is known; 0 when memory runs out. `mutex` held. */
int offering_fill(const pages_state *pages, forebay_pages_offers_answer *answer);

/** Whether a listing offers what another did not, NULL for none so far. */
int offering_is_new(const cJSON *before, const cJSON *listing);

/** Whether other connectors are on than before. */
int offering_has_other_connectors(const known *before, const known *now);

#endif
