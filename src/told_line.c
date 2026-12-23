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

int told_line_is(const char *text, size_t length, const char *line_break) {
    if (!begins_with(text, length, TOLD_LINE_START)) {
        return 0;
    }
    const char *sign_in = text + strlen(TOLD_LINE_START);
    size_t left = length - strlen(TOLD_LINE_START);
    while (ends_with(sign_in, left, line_break)) {
        left -= strlen(line_break);
    }
    return left > strlen(TOLD_LINE_END) && ends_with(sign_in, left, TOLD_LINE_END) &&
           !holds(sign_in, left, TOLD_LINE_END " ") && !holds(sign_in, left, line_break);
}
