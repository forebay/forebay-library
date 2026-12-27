#ifndef ANTHROPIC_MARKS_H
#define ANTHROPIC_MARKS_H

#include "cJSON.h"

/**
 * @file
 * What tells the answers of a provider from those of the application's own service in one conversation: a signature of a
 * provider is written to the client behind a mark, which no signature of that service begins with, and taken off again on
 * its way back to a provider. Thinking a provider did not sign gets the mark alone, and comes back with an empty signature. A tool id that service would refuse goes the same way in a form it accepts.
 */

/** What a marked signature begins with. */
#define ANTHROPIC_SIGNATURE_MARK "forebay:"

/** Marks the blocks of a response about to be written; 0 when memory runs out. */
int anthropic_mark_response(cJSON *response);

/**
 * Marks the tool call in the data of a stream's frame about to be written, and its signature when a mark `is_due`
 * (anthropic_unsigned.h), so that the parts of one signature joined hold one mark; 0 when memory runs out. A block nobody signed
 * needs a frame of its own.
 */
int anthropic_mark_frame(cJSON *data, int is_due);

/**
 * Takes the lines that told the user something (told_line.h), which are no model's words, off a request read from a client,
 * and off one that `is_shared` with the own service the marks too, and with them the thinking that service signed, which no
 * other can read. A message left with nothing goes too, as a provider may refuse an empty one; 0 when memory runs out.
 */
int anthropic_take_marks_off(cJSON *request, int is_shared);

#endif
