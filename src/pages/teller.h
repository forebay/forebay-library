#ifndef FOREBAY_PAGES_TELLER_H
#define FOREBAY_PAGES_TELLER_H

#include "pages/sheet.h"
#include "terminal/pages.h"

/** Hands a sheet's parts to the terminal in their order; for one memory ran out over, that alone is said. */
void teller_tell(const terminal_writer *writer, const sheet *sheet);

#endif
