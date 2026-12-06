#ifndef WIRE_WRITER_H
#define WIRE_WRITER_H

#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"
#include "forebay/ir.h"
#include "spisor/status.h"
#include "spisor/value.h"

/**
 * One wire body being built. `status` holds the first failure, OUT_OF_MEMORY or MALFORMED for a value tree that
 * spisor_value_check refuses, with `member` naming that value; after it every function adds nothing, and the caller
 * deletes what was built.
 */
typedef struct wire_writer {
    spisor_status status;
    const char *member;
} wire_writer;

/** A new object, NULL once the writer has failed. */
cJSON *wire_new_object(wire_writer *writer);

/** A new array, NULL once the writer has failed. */
cJSON *wire_new_array(wire_writer *writer);

/** Appends `item`, which it consumes. A NULL item is memory that ran out while it was built. */
void wire_append(wire_writer *writer, cJSON *array, cJSON *item);

/**
 * Sets a member to `item`, which it consumes, replacing one of the same key at its position. A NULL item is memory
 * that ran out while it was built.
 */
void wire_set(wire_writer *writer, cJSON *object, const char *key, cJSON *item);

void wire_set_text(wire_writer *writer, cJSON *object, const char *key, const char *text);
/** Sets a member to `text`, or to null when it is NULL. */
void wire_set_text_or_null(wire_writer *writer, cJSON *object, const char *key, const char *text);
void wire_set_count(wire_writer *writer, cJSON *object, const char *key, uint64_t count);
void wire_set_number(wire_writer *writer, cJSON *object, const char *key, double number);
void wire_set_flag(wire_writer *writer, cJSON *object, const char *key, uint32_t flag);

/**
 * A value as new JSON, NULL once the writer has failed; a value spisor_value_check refuses fails it, naming `member`.
 */
cJSON *wire_json_of(wire_writer *writer, const spisor_value *value, const char *member);

/** Sets a member to a value, `member` naming it should it be refused. */
void wire_set_value(wire_writer *writer, cJSON *object, const char *key, const spisor_value *value,
                    const char *member);

/** Sets every member of a record, in order; anything else sets none. */
void wire_set_record(wire_writer *writer, cJSON *object, const spisor_value *record, const char *member);

/** The value when it is of kind `kind`, else NULL. */
const spisor_value *wire_value_of_kind(const spisor_value *value, spisor_value_kind kind);

/** Whether the value is a whole number from 0 to 2^53, setting `*count` to it. */
int wire_value_count(const spisor_value *value, uint64_t *count);

/** The member of an extensions record, NULL for none or when `extensions` is not a record. */
const spisor_value *wire_extension_of(const spisor_value *extensions, const char *key);

/** Whether the extension is the boolean true. */
int wire_extension_flag_is_set(const spisor_value *extensions, const char *key);

/**
 * Sets the members of an extensions record a consumer gave, those whose key does not begin with `$`, then the wire
 * members the service whose note is `own_extra_key` kept when it read the owner, `$` keys among them as the wire had
 * them. The rule this enforces: no note ever reaches a wire, and no `$` member crosses formats; a client's own `$`
 * member is client data, so it is written back within the format that carried it, and only there.
 */
void wire_set_extensions(wire_writer *writer, cJSON *object, const spisor_value *extensions,
                         const char *own_extra_key);

/** Whether a block is a text block with no cache control and no extensions, as one read from a string is. */
int wire_is_plain_text(const forebay_ir_block *block);

/**
 * Whether `blocks` are written back as a string: `extensions` has `flag` set, which says the string was read as one
 * text block, and that block is still plain, with no cache control and no extensions.
 */
int wire_is_written_as_string(const spisor_value *extensions, const char *flag, const forebay_ir_block *blocks,
                              size_t count);

#endif
