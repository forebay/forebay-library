#ifndef TOLD_LINE_H
#define TOLD_LINE_H

#include <stddef.h>

/**
 * @file
 * The lines that tell the user of a refused login or key, or of a program turned away, before a model's answer, each a text block of its own that is taken
 * out of the conversation before any model reads it. Between the two parts of the first two stands what the user does to sign in, or
 * the model the key is for.
 */
#define TOLD_LOGIN_START "forebay: Your own login was refused, so another model answers until you sign in again: "
#define TOLD_LOGIN_END "."
#define TOLD_KEY_START "forebay: The key for "
#define TOLD_KEY_END " was refused, so another model answers until you change it."
#define TOLD_STRANGER "forebay: Another program asked this window's proxy for something without its address and was refused."

/**
 * Whether the text of a block is one of those lines and nothing more, but for line breaks after it.
 *
 * @param line_break how the text holds one, as itself or as JSON escapes it.
 */
int told_line_is(const char *text, size_t length, const char *line_break);

#endif
