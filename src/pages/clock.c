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

typedef struct limit_end {
    long days;
    int week_day;
    char time[16];
    char date[16];
} limit_end;

/** 0 once it has passed, and for what is no time. */
static int end_of(const pages_clock *clock, double until, limit_end *limit) {
    double now = clock->now();
    struct tm end;
    struct tm today;
    if (!isfinite(until) || until <= now || until > LAST_MOMENT ||
        !clock->local((time_t)(ceil(until / MINUTE_MILLISECONDS) * 60), &end) ||
        !clock->local((time_t)(now / 1000), &today)) {
        return 0;
    }
    limit->days = days_of(&end) - days_of(&today);
    limit->week_day = end.tm_wday;
    snprintf(limit->time, sizeof limit->time, "%02d:%02d", end.tm_hour % 24, end.tm_min % 60);
    snprintf(limit->date, sizeof limit->date, "%04d-%02d-%02d", (end.tm_year + 1900) % 10000, (end.tm_mon + 1) % 100,
             end.tm_mday % 100);
    return 1;
}

const char *pages_until(sheet *sheet, const pages_clock *clock, double until) {
    limit_end end;
    if (!end_of(clock, until, &end)) {
        return NULL;
    }
    if (end.days == 0) {
        return sheet_copy(sheet, end.time);
    }
    return sheet_joined(sheet, end.days == 1 ? "tomorrow" : end.date, " ", end.time, NULL);
}

const char *pages_until_in_short(sheet *sheet, const pages_clock *clock, double until) {
    static const char *const WEEK_DAYS[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    limit_end end;
    if (!end_of(clock, until, &end)) {
        return NULL;
    }
    if (end.days == 0) {
        return sheet_copy(sheet, end.time);
    }
    return end.days < 7 ? sheet_joined(sheet, WEEK_DAYS[end.week_day], " ", end.time, NULL) : sheet_copy(sheet, end.date);
}

void pages_moment(char *text, const pages_clock *clock, double at) {
    struct tm shown;
    text[0] = '\0';
    if (isfinite(at) && at > 0 && at <= LAST_MOMENT && clock->local((time_t)(at / 1000), &shown)) {
        snprintf(text, PAGES_MOMENT_SIZE, "%04d-%02d-%02d %02d:%02d", (shown.tm_year + 1900) % 10000, (shown.tm_mon + 1) % 100,
                 shown.tm_mday % 100, shown.tm_hour % 24, shown.tm_min % 60);
    }
}
