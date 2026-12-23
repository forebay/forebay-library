#include "json_scan.h"

#include <string.h>

#define MOST_DEPTH 256

static int is_at(const json_scan *scan, char wanted) {
    return scan->at < scan->length && scan->bytes[scan->at] == (uint8_t)wanted;
}

static int take(json_scan *scan, char wanted) {
    int is_there = is_at(scan, wanted);
    scan->at += (size_t)is_there;
    return is_there;
}

static void skip_space(json_scan *scan) {
    while (is_at(scan, ' ') || is_at(scan, '\n') || is_at(scan, '\r') || is_at(scan, '\t')) {
        scan->at++;
    }
}

static int is_digit_at(const json_scan *scan) {
    return scan->at < scan->length && scan->bytes[scan->at] >= '0' && scan->bytes[scan->at] <= '9';
}

static int skip_digits(json_scan *scan) {
    size_t start = scan->at;
    while (is_digit_at(scan)) {
        scan->at++;
    }
    return scan->at > start;
}

static int skip_number(json_scan *scan) {
    (void)take(scan, '-');
    if (!take(scan, '0') && !skip_digits(scan)) {
        return 0;
    }
    if (take(scan, '.') && !skip_digits(scan)) {
        return 0;
    }
    if (take(scan, 'e') || take(scan, 'E')) {
        (void)(take(scan, '+') || take(scan, '-'));
        return skip_digits(scan);
    }
    return 1;
}

static int is_hex(uint8_t byte) {
    return (byte >= '0' && byte <= '9') || (byte >= 'a' && byte <= 'f') || (byte >= 'A' && byte <= 'F');
}

static int skip_escape(json_scan *scan) {
    static const char simple[] = "\"\\/bfnrt";
    if (scan->at >= scan->length) {
        return 0;
    }
    uint8_t kind = scan->bytes[scan->at++];
    if (kind != 'u') {
        return kind != 0 && strchr(simple, kind) != NULL;
    }
    for (int index = 0; index < 4; index++, scan->at++) {
        if (scan->at >= scan->length || !is_hex(scan->bytes[scan->at])) {
            return 0;
        }
    }
    return 1;
}

static int skip_text(json_scan *scan) {
    if (!take(scan, '"')) {
        return 0;
    }
    while (scan->at < scan->length) {
        uint8_t byte = scan->bytes[scan->at++];
        if (byte == '"') {
            return 1;
        }
        if (byte < 0x20 || (byte == '\\' && !skip_escape(scan))) {
            return 0;
        }
    }
    return 0;
}

static int skip_word(json_scan *scan, const char *word) {
    size_t length = strlen(word);
    if (scan->length - scan->at < length || memcmp(scan->bytes + scan->at, word, length) != 0) {
        return 0;
    }
    scan->at += length;
    return 1;
}

int json_scan_open(json_scan *scan, char open, json_items *items) {
    *items = (json_items){open == '{' ? '}' : ']', 1, 0};
    skip_space(scan);
    return take(scan, open);
}

int json_scan_next(json_scan *scan, json_items *items) {
    skip_space(scan);
    if (take(scan, items->close)) {
        items->is_over = 1;
        return 1;
    }
    int is_apart = items->is_first || take(scan, ',');
    items->is_first = 0;
    skip_space(scan);
    return is_apart;
}

int json_scan_name(json_scan *scan, json_span *name) {
    name->start = scan->at;
    if (!skip_text(scan)) {
        return 0;
    }
    name->end = scan->at;
    skip_space(scan);
    return take(scan, ':');
}

static int skip_value(json_scan *scan, int depth);

static int skip_items(json_scan *scan, char open, int depth) {
    json_items items;
    json_span name;
    if (depth >= MOST_DEPTH || !json_scan_open(scan, open, &items)) {
        return 0;
    }
    while (json_scan_next(scan, &items)) {
        if (items.is_over) {
            return 1;
        }
        if ((open == '{' && !json_scan_name(scan, &name)) || !skip_value(scan, depth + 1)) {
            return 0;
        }
    }
    return 0;
}

static int skip_value(json_scan *scan, int depth) {
    skip_space(scan);
    if (is_at(scan, '{') || is_at(scan, '[')) {
        return skip_items(scan, (char)scan->bytes[scan->at], depth);
    }
    if (is_at(scan, '"')) {
        return skip_text(scan);
    }
    return is_at(scan, 't')   ? skip_word(scan, "true")
           : is_at(scan, 'f') ? skip_word(scan, "false")
           : is_at(scan, 'n') ? skip_word(scan, "null")
                              : skip_number(scan);
}

int json_scan_value(json_scan *scan, json_span *value) {
    skip_space(scan);
    value->start = scan->at;
    int is_value = skip_value(scan, 0);
    value->end = scan->at;
    return is_value;
}

int json_scan_is_done(json_scan *scan) {
    skip_space(scan);
    return scan->at == scan->length;
}

int json_span_is(const uint8_t *bytes, json_span span, const char *text) {
    size_t length = strlen(text);
    return span.end - span.start == length + 2 && bytes[span.start] == '"' && memcmp(bytes + span.start + 1, text, length) == 0;
}

int json_span_is_escaped(const uint8_t *bytes, json_span span) {
    return span.end > span.start && bytes[span.start] == '"' && memchr(bytes + span.start, '\\', span.end - span.start) != NULL;
}
