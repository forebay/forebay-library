#ifndef FOREBAY_PAGES_UNTOLD_FILE_H
#define FOREBAY_PAGES_UNTOLD_FILE_H

#include "cJSON.h"

/**
 * @file
 * How runs ended that no page was drawn with before the pages were closed: `<state>/hosts/<host id>/forebay/untold.json`,
 * `{format, untold: {<key>: {plugin, action, ended, isWordless?, at}}}`, among the host's own files, which go when the host is removed.
 * `plugin` and `action` are ids, `ended` a word of these pages, `isWordless` set where nothing was said, and `at` milliseconds since the Unix epoch. An entry without a
 * `plugin` stands for runs that memory did not reach to name.
 *
 * No text a plugin or `run_action` made is ever in it, since a secret in there may be shortened, broken over lines or one the
 * plugin made itself, which nothing here could recognise. On POSIX only the user may read it.
 */

/** What the file holds, an object to delete, empty for none; NULL when memory ran out. One that is too large, that a newer
 * version wrote or that cannot be read counts as none and is left as it is. */
cJSON *untold_file_read(const char *state, const char *host_id);

/**
 * Adds the entries of the array `added`, and takes out those of `removed`'s keys, each NULL for none. 0 when the file is as it
 * was: it cannot be written, is one that untold_file_read leaves alone, another program has it, memory ran out, or the host
 * is not registered any more, whose folder is not to come back. The oldest entries go when it would grow too large.
 */
int untold_file_change(const char *state, const char *host_id, const cJSON *added, const cJSON *removed);

#endif
