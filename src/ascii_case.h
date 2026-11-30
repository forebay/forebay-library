#ifndef ASCII_CASE_H
#define ASCII_CASE_H

#include <stddef.h>

/** `letter` in lower case when it is an ASCII capital, else unchanged, whatever the C locale. */
static inline char ascii_lower(char letter) {
    return letter >= 'A' && letter <= 'Z' ? (char)(letter - 'A' + 'a') : letter;
}

/** `letter` in upper case when it is an ASCII small letter, else unchanged, whatever the C locale. */
static inline char ascii_upper(char letter) {
    return letter >= 'a' && letter <= 'z' ? (char)(letter - 'a' + 'A') : letter;
}

static inline int ascii_equals_ignoring_case(const char *left, const char *right) {
    for (; *left != '\0' && *right != '\0'; left++, right++) {
        if (ascii_lower(*left) != ascii_lower(*right)) {
            return 0;
        }
    }
    return *left == *right;
}

static inline int ascii_starts_with_ignoring_case(const char *text, const char *prefix) {
    for (; *prefix != '\0'; text++, prefix++) {
        if (*text == '\0' || ascii_lower(*text) != ascii_lower(*prefix)) {
            return 0;
        }
    }
    return 1;
}

static inline int ascii_is_one_of_ignoring_case(const char *name, const char *const *names, size_t count) {
    for (size_t index = 0; index < count; index++) {
        if (ascii_equals_ignoring_case(name, names[index])) {
            return 1;
        }
    }
    return 0;
}

#endif
