#ifndef FOREBAY_PAGES_OPEN_H
#define FOREBAY_PAGES_OPEN_H

#include "forebay/pages.h"
#include "pages/clock.h"
#include "pages/thread.h"

/** forebay_pages_definition's open, with the clock and the threads to use. */
spisor_status pages_open_with(const pages_clock *clock, const pages_threads *threads,
                              const forebay_pages_open_argument *argument, forebay_pages_handle **pages,
                              const terminal_program **program, spisor_refusal *refusal);

#endif
