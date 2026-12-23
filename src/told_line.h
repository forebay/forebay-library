#ifndef TOLD_LINE_H
#define TOLD_LINE_H

#include <stddef.h>

/**
 * @file
 * The line that tells the user of a refused login before a model's answer, a text block of its own that is taken out of
 * the conversation before any model reads it. What the user does to sign in stands between its two parts.
 */
#define TOLD_LINE_START "forebay: Your own login was refused, so another model answers until you sign in again: "
#define TOLD_LINE_END "."

/**
 * Whether the text of a block is that line and nothing more, but for line breaks after it.
 *
 * @param line_break how the text holds one, as itself or as JSON escapes it.
 */
int told_line_is(const char *text, size_t length, const char *line_break);

#endif
