#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "pages/clock.h"

#include <math.h>
#include <stdio.h>

#define MINUTE_MILLISECONDS 60000.0
/** The year 9999, past which no date is written with four digits. */
#define LAST_MOMENT 253402214400000.0

static double system_now(void) {
    struct timespec now;
    return timespec_get(&now, TIME_UTC) == TIME_UTC ? (double)now.tv_sec * 1000.0 + (double)(now.tv_nsec / 1000000) : 0;
}

static int system_local(time_t moment, struct tm *shown) {
#if defined(_WIN32)
    return localtime_s(shown, &moment) == 0;
#else
    return localtime_r(&moment, shown) != NULL;
#endif
}

const pages_clock PAGES_SYSTEM_CLOCK = {system_now, system_local};

/** The days since 1970-01-01, counted in years that begin in March, so that a leap day ends one. */
static long days_of(const struct tm *shown) {
    long year = shown->tm_year + 1900L - (shown->tm_mon < 2);
    long month = (shown->tm_mon + 10) % 12;
    return year * 365 + year / 4 - year / 100 + year / 400 + (153 * month + 2) / 5 + shown->tm_mday - 719469;
}

const char *pages_until(sheet *sheet, const pages_clock *clock, double until) {
    double now = clock->now();
    struct tm end;
    struct tm today;
    char time_text[16];
    char date_text[32];
    if (!isfinite(until) || until <= now || until > LAST_MOMENT ||
        !clock->local((time_t)(ceil(until / MINUTE_MILLISECONDS) * 60), &end) ||
        !clock->local((time_t)(now / 1000), &today)) {
        return NULL;
    }
    long days = days_of(&end) - days_of(&today);
    snprintf(time_text, sizeof time_text, "%02d:%02d", end.tm_hour % 24, end.tm_min % 60);
    if (days == 0) {
        return sheet_copy(sheet, time_text);
    }
    if (days == 1) {
        return sheet_joined(sheet, "tomorrow ", time_text, NULL);
    }
    snprintf(date_text, sizeof date_text, "%04d-%02d-%02d ", (end.tm_year + 1900) % 10000, (end.tm_mon + 1) % 100,
             end.tm_mday % 100);
    return sheet_joined(sheet, date_text, time_text, NULL);
}
