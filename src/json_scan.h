#ifndef JSON_SCAN_H
#define JSON_SCAN_H

#include <stddef.h>
#include <stdint.h>

/**
 * @file
 * Where the parts of a JSON text stand, without a copy of any: for a caller that must hand every byte on as it came but the
 * few it takes out. Every function answers 0 at the first byte that is no JSON, or nested deeper than it follows.
 */

typedef struct json_scan {
    const uint8_t *bytes;
    size_t length;
    size_t at;
} json_scan;

/** A value from its first byte to the one past its last. */
typedef struct json_span {
    size_t start;
    size_t end;
} json_span;

/** The scan's place in a list or a record: set `is_first` to 1 at its opening bracket. */
typedef struct json_items {
    char close;
    int is_first;
    int is_over;
} json_items;

/** Begins the list or the record `open` opens, at the scan's place. */
int json_scan_open(json_scan *scan, char open, json_items *items);

/** Moves to the next element, `is_over` set past the closing bracket. */
int json_scan_next(json_scan *scan, json_items *items);

/** The value at the scan's place, moving past it. */
int json_scan_value(json_scan *scan, json_span *value);

/** The name of a record's member and the colon after it, moving past both. */
int json_scan_name(json_scan *scan, json_span *name);

/** Whether nothing but space is left. */
int json_scan_is_done(json_scan *scan);

/** Whether the span is the text `text`, written without an escape. */
int json_span_is(const uint8_t *bytes, json_span span, const char *text);

/** Whether the span is a text that holds an escape. */
int json_span_is_escaped(const uint8_t *bytes, json_span span);

#endif
