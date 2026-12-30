#ifndef FOREBAY_PAGES_CLOCK_H
#define FOREBAY_PAGES_CLOCK_H

#include <time.h>

#include "pages/sheet.h"

/** `now` in milliseconds since the Unix epoch, and `local` a moment in seconds as the user's clock shows it. */
typedef struct pages_clock {
    double (*now)(void);
    int (*local)(time_t moment, struct tm *shown);
} pages_clock;

extern const pages_clock PAGES_SYSTEM_CLOCK;

/**
 * `until` as `15:40`, `tomorrow 09:05` or `2026-12-31 09:05`, a started minute counted whole so that a limit is over
 * when the clock shows it; NULL once it has passed, and for what is no time.
 */
const char *pages_until(sheet *sheet, const pages_clock *clock, double until);

/** The same in at most 10 letters, for a narrow column: `15:40`, `Sun 09:05` within six days, else `2026-12-31`. */
const char *pages_until_in_short(sheet *sheet, const pages_clock *clock, double until);

#define PAGES_MOMENT_SIZE 32

/** A moment as `2026-12-31 09:05` in a text of PAGES_MOMENT_SIZE, empty for what is no time. */
void pages_moment(char *text, const pages_clock *clock, double at);

#endif
