#include "told_line.h"

#include <string.h>

static int begins_with(const char *text, size_t length, const char *start) {
    return length >= strlen(start) && memcmp(text, start, strlen(start)) == 0;
}

static int ends_with(const char *text, size_t length, const char *end) {
    return length >= strlen(end) && memcmp(text + length - strlen(end), end, strlen(end)) == 0;
}

static int holds(const char *text, size_t length, const char *part) {
    for (size_t index = 0; index < length; index++) {
        if (begins_with(text + index, length - index, part)) {
            return 1;
        }
    }
    return 0;
}

/** Whether the end occurs with more words after it, so a model went on where the line stops. */
static int goes_on_after(const char *text, size_t length, const char *end) {
    for (size_t index = 0; index < length; index++) {
        if (begins_with(text + index, length - index, end) && index + strlen(end) < length && text[index + strlen(end)] == ' ') {
            return 1;
        }
    }
    return 0;
}

static int is_line_of(const char *text, size_t length, const char *start, const char *end, const char *line_break) {
    if (!begins_with(text, length, start)) {
        return 0;
    }
    const char *told = text + strlen(start);
    size_t left = length - strlen(start);
    return left > strlen(end) && ends_with(told, left, end) && !goes_on_after(told, left, end) && !holds(told, left, line_break);
}

int told_line_is(const char *text, size_t length, const char *line_break) {
    while (ends_with(text, length, line_break)) {
        length -= strlen(line_break);
    }
    return (length == strlen(TOLD_STRANGER) && begins_with(text, length, TOLD_STRANGER)) ||
           is_line_of(text, length, TOLD_LOGIN_START, TOLD_LOGIN_END, line_break) ||
           is_line_of(text, length, TOLD_KEY_START, TOLD_KEY_END, line_break) ||
           is_line_of(text, length, TOLD_CHANGED_START, TOLD_CHANGED_END, line_break) ||
           is_line_of(text, length, TOLD_UNSURE_START, TOLD_UNSURE_END, line_break) ||
           (is_line_of(text, length, TOLD_WINDOW_START, TOLD_WINDOW_END, line_break) && holds(text, length, TOLD_WINDOW_MIDDLE));
}
