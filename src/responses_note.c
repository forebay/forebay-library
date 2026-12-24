#include <string.h>

#include "answer_storage.h"
#include "naula/json.h"
#include "responses_codec.h"
#include "spisor/allocation.h"
#include "spisor/json_write.h"
#include "wire_read.h"

static const char NOTE_PREFIX[] = "$responses:";

#define PREFIX_LENGTH (sizeof NOTE_PREFIX - 1)

/** The signature of a note `{"origin","item"}` whose item it deletes; NULL once memory has run out. */
static const char *note_of(wire_reader *reader, cJSON *item, const char *origin) {
    cJSON *note = cJSON_CreateObject();
    int whole = item != NULL && note != NULL && cJSON_AddStringToObject(note, "origin", origin) != NULL &&
                cJSON_AddItemToObject(note, "item", item);
    if (!whole) {
        cJSON_Delete(item);
    }
    char *text = whole ? spisor_json_stringify(note) : NULL;
    cJSON_Delete(note);
    size_t length = text == NULL ? 0 : strlen(text);
    char *signature = text == NULL ? NULL : wire_take(reader, PREFIX_LENGTH + length + 1, 1);
    if (signature != NULL) {
        memcpy(signature, NOTE_PREFIX, PREFIX_LENGTH);
        memcpy(signature + PREFIX_LENGTH, text, length);
    }
    spisor_memory_release(text);
    reader->out_of_memory |= signature == NULL;
    return signature;
}

/** Whether an item holds its thinking itself, so that a vendor that stored nothing can go on from it. */
static int holds_its_thinking(const cJSON *item) {
    const char *encrypted = wire_string(wire_member(item, "encrypted_content"));
    return (encrypted != NULL && encrypted[0] != '\0') ||
           cJSON_GetArraySize(wire_list(wire_member(item, "content"))) > 0;
}

const char *responses_reasoning_note(wire_reader *reader, const cJSON *item, const char *origin) {
    if (origin == NULL || reader->out_of_memory || !holds_its_thinking(item)) {
        return NULL;
    }
    return note_of(reader, cJSON_Duplicate(item, 1), origin);
}

const char *responses_message_note(wire_reader *reader, const cJSON *item, const char *origin) {
    const char *phase = wire_string(wire_member(item, "phase"));
    const char *id = wire_string(wire_member(item, "id"));
    if (origin == NULL || reader->out_of_memory || phase == NULL || id == NULL) {
        return NULL;
    }
    cJSON *held = cJSON_CreateObject();
    if (cJSON_AddStringToObject(held, "type", "message") == NULL || cJSON_AddStringToObject(held, "id", id) == NULL ||
        cJSON_AddStringToObject(held, "phase", phase) == NULL) {
        cJSON_Delete(held);
        held = NULL;
    }
    return note_of(reader, held, origin);
}

static responses_note_kind kind_of(const cJSON *item) {
    if (responses_is_type(item, "reasoning")) {
        return RESPONSES_NOTE_REASONING;
    }
    return responses_is_type(item, "message") ? RESPONSES_NOTE_MESSAGE : RESPONSES_NOTE_FOREIGN;
}

/** A copy of an item with the members it has of `names`, each of the kind it must be; NULL once memory has run out. */
static cJSON *known_members_of(const cJSON *item, const char *const *names, size_t count, const char *lists) {
    cJSON *known = cJSON_CreateObject();
    for (size_t index = 0; known != NULL && index < count; index++) {
        const cJSON *member = wire_member(item, names[index]);
        int is_list = strstr(lists, names[index]) != NULL;
        cJSON *copy = (is_list ? cJSON_IsArray(member) : cJSON_IsString(member)) ? cJSON_Duplicate(member, 1) : NULL;
        if (copy != NULL && !cJSON_AddItemToObject(known, names[index], copy)) {
            cJSON_Delete(copy);
            copy = NULL;
        }
        if (copy == NULL && (is_list ? cJSON_IsArray(member) : cJSON_IsString(member))) {
            cJSON_Delete(known);
            return NULL;
        }
    }
    return known;
}

/** @implNote `signature` is OpenRouter's, whose page asks for it back unchanged; the others are OpenAI's. */
static cJSON *known_item(const cJSON *item, responses_note_kind kind) {
    static const char *const REASONING[] = {"id", "type", "summary", "content", "encrypted_content", "signature", "status"};
    static const char *const MESSAGE[] = {"type", "id", "phase"};
    return kind == RESPONSES_NOTE_REASONING
               ? known_members_of(item, REASONING, sizeof REASONING / sizeof REASONING[0], "summary content")
               : known_members_of(item, MESSAGE, sizeof MESSAGE / sizeof MESSAGE[0], "");
}

responses_note_kind responses_read_note(const char *signature, const char *origin, cJSON **item) {
    *item = NULL;
    if (signature == NULL || origin == NULL || strncmp(signature, NOTE_PREFIX, PREFIX_LENGTH) != 0) {
        return RESPONSES_NOTE_FOREIGN;
    }
    cJSON *note = NULL;
    const char *reason = NULL;
    const char *text = signature + PREFIX_LENGTH;
    if (naula_json_parse_keeping_last_value((const uint8_t *)text, strlen(text), &note, &reason) ==
        NAULA_OUT_OF_MEMORY) {
        return RESPONSES_NOTE_OUT_OF_MEMORY;
    }
    const char *from = wire_string(wire_member(note, "origin"));
    responses_note_kind kind =
        from != NULL && strcmp(from, origin) == 0 ? kind_of(wire_member(note, "item")) : RESPONSES_NOTE_FOREIGN;
    if (kind != RESPONSES_NOTE_FOREIGN) {
        *item = known_item(wire_member(note, "item"), kind);
        kind = *item == NULL ? RESPONSES_NOTE_OUT_OF_MEMORY : kind;
    }
    cJSON_Delete(note);
    return kind;
}
