#ifndef TOLD_LINE_H
#define TOLD_LINE_H

#include <stddef.h>

/**
 * @file
 * The lines that tell the user of a refused login or key, of a window that cannot use the login, of a model whose provider changed
 * or may not be the only one, or of a program turned away, before a model's answer, each a text block of its own that is taken out
 * of the conversation before any model reads it. Between the two parts of all but the last stands what the user does to sign in, the
 * model the key is for, the login's name and who answers in its place, with TOLD_WINDOW_MIDDLE between those two, or who answers.
 * A provider or a model may be called anything, so a line that names one ends with words of its own; only the login's ends as any
 * sentence does.
 */
#define TOLD_LOGIN_START "forebay: Your own login was refused, so another model answers until you sign in again: "
#define TOLD_LOGIN_END "."
#define TOLD_KEY_START "forebay: The key for "
#define TOLD_KEY_END " was refused, so another one answers until you change it."
#define TOLD_WINDOW_START "forebay: This window was opened without your "
#define TOLD_WINDOW_MIDDLE ". Open a new one to use it; until then "
#define TOLD_WINDOW_END " answers."
#define TOLD_CHANGED_START "forebay: The provider of a model changed: "
#define TOLD_CHANGED_END " Put the model in a slot of the model map to keep it at one."
#define TOLD_UNSURE_START "forebay: Another provider may offer this model too: "
#define TOLD_UNSURE_END " One provider has not said which models it serves."
#define TOLD_STRANGER "forebay: Another program asked this window's proxy for something without its address and was refused."

/**
 * Whether the text of a block is one of those lines and nothing more, but for line breaks after it. A model's answer that is on one
 * line, begins as one of them and ends as it does is taken for it.
 *
 * @param line_break how the text holds one, as itself or as JSON escapes it.
 */
int told_line_is(const char *text, size_t length, const char *line_break);

#endif
