#include "anthropic_marks.h"

#include <stdio.h>
#include <string.h>

#include "spisor/allocation.h"
#include "told_line.h"

/** What a tool id written in the form the own service accepts begins with, before the id's bytes in hex. */
#define ID_MARK "forebay-"

static const char *text_of(const cJSON *object, const char *name) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, name));
}

static int is_of_type(const cJSON *block, const char *type) {
    const char *own = text_of(block, "type");
    return own != NULL && strcmp(own, type) == 0;
}

static int is_of_role(const cJSON *message, const char *role) {
    const char *own = text_of(message, "role");
    return own != NULL && strcmp(own, role) == 0;
}

static int begins_with(const char *text, const char *start) {
    return text != NULL && strncmp(text, start, strlen(start)) == 0;
}

/** Sets a member there already to text, which it frees; 0 when memory runs out, as for a NULL text. */
static int replace_text(cJSON *object, const char *name, char *text) {
    cJSON *item = text == NULL ? NULL : cJSON_CreateString(text);
    spisor_memory_release(text);
    if (item == NULL || !cJSON_ReplaceItemInObjectCaseSensitive(object, name, item)) {
        cJSON_Delete(item);
        return 0;
    }
    return 1;
}

static char *joined(const char *start, const char *end) {
    size_t length = strlen(start);
    char *text = spisor_memory_allocate(length + strlen(end) + 1);
    if (text != NULL) {
        memcpy(text, start, length);
        strcpy(text + length, end);
    }
    return text;
}

/** Marks a block's signature, which is the mark alone for a block without one. */
static int mark_seal(cJSON *block, const char *name) {
    const char *text = text_of(block, name);
    if (text != NULL) {
        return replace_text(block, name, joined(ANTHROPIC_SIGNATURE_MARK, text));
    }
    cJSON_DeleteItemFromObjectCaseSensitive(block, name);
    return cJSON_AddStringToObject(block, name, ANTHROPIC_SIGNATURE_MARK) != NULL;
}

/** Whether the own service accepts the id as it is, and none of ours would be read out of it. */
static int is_plain_id(const char *id) {
    static const char letters[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-";
    return id[strspn(id, letters)] == '\0' && !begins_with(id, ID_MARK);
}

static char *hex_id(const char *id) {
    size_t start = strlen(ID_MARK);
    char *text = spisor_memory_allocate(start + strlen(id) * 2 + 1);
    if (text != NULL) {
        strcpy(text, ID_MARK);
        for (size_t index = 0; id[index] != '\0'; index++) {
            snprintf(text + start + index * 2, 3, "%02x", (unsigned)(unsigned char)id[index]);
        }
    }
    return text;
}

static int mark_id(cJSON *block) {
    const char *id = text_of(block, "id");
    return id == NULL || id[0] == '\0' || is_plain_id(id) || replace_text(block, "id", hex_id(id));
}

/** The member a thinking block of either kind is signed with, NULL for any other block. */
static const char *seal_of(const cJSON *block) {
    return is_of_type(block, "thinking") ? "signature" : is_of_type(block, "redacted_thinking") ? "data" : NULL;
}

static int mark_call(cJSON *block) {
    return !is_of_type(block, "tool_use") || mark_id(block);
}

static int mark_block(cJSON *block) {
    const char *seal = seal_of(block);
    return seal == NULL ? mark_call(block) : mark_seal(block, seal);
}

/** @implNote An empty signature stays, since the mark of a block nobody signed is written as the block ends. */
static int mark_signature(cJSON *delta) {
    const char *signature = text_of(delta, "signature");
    return signature == NULL || signature[0] == '\0' || mark_seal(delta, "signature");
}

int anthropic_mark_response(cJSON *response) {
    cJSON *block = NULL;
    cJSON_ArrayForEach(block, cJSON_GetObjectItemCaseSensitive(response, "content")) {
        if (!mark_block(block)) {
            return 0;
        }
    }
    return 1;
}

int anthropic_mark_frame(cJSON *data) {
    cJSON *delta = cJSON_GetObjectItemCaseSensitive(data, "delta");
    return is_of_type(data, "content_block_start") ? mark_call(cJSON_GetObjectItemCaseSensitive(data, "content_block"))
                                                   : !is_of_type(delta, "signature_delta") || mark_signature(delta);
}

static int hex_value(char digit) {
    return digit >= '0' && digit <= '9' ? digit - '0' : digit >= 'a' && digit <= 'f' ? digit - 'a' + 10 : -1;
}

/** The id hex_id wrote, to free; NULL for a text it did not write, or when memory runs out with *out_of_memory set. */
static char *id_of_hex(const char *hex, int *out_of_memory) {
    size_t length = strlen(hex) / 2;
    if (length == 0 || hex[length * 2] != '\0' || hex[strspn(hex, "0123456789abcdef")] != '\0') {
        return NULL;
    }
    char *id = spisor_memory_allocate(length + 1);
    *out_of_memory = id == NULL;
    for (size_t index = 0; id != NULL && index < length; index++) {
        id[index] = (char)(hex_value(hex[index * 2]) * 16 + hex_value(hex[index * 2 + 1]));
    }
    if (id != NULL) {
        id[length] = '\0';
    }
    return id;
}

static int take_id_back(cJSON *block, const char *name) {
    const char *text = text_of(block, name);
    int out_of_memory = 0;
    char *id = begins_with(text, ID_MARK) ? id_of_hex(text + strlen(ID_MARK), &out_of_memory) : NULL;
    return id == NULL ? !out_of_memory : replace_text(block, name, id);
}

/** Whether the own service signed the block, which then has a signature without our mark. */
static int is_sealed_by_own(const cJSON *block, const char *name) {
    const char *text = text_of(block, name);
    return text != NULL && text[0] != '\0' && !begins_with(text, ANTHROPIC_SIGNATURE_MARK);
}

static int take_mark_off(cJSON *block, const char *name) {
    const char *text = text_of(block, name);
    return !begins_with(text, ANTHROPIC_SIGNATURE_MARK) ||
           replace_text(block, name, joined("", text + strlen(ANTHROPIC_SIGNATURE_MARK)));
}

/** Whether the block is a line that told the user something before the answer of an assistant's message. */
static int is_told_line(const cJSON *message, const cJSON *block) {
    const char *text = text_of(block, "text");
    return is_of_role(message, "assistant") && is_of_type(block, "text") && text != NULL && told_line_is(text, strlen(text), "\n");
}

/** The blocks of the message, NULL for none or for a text in their place. */
static cJSON *first_block_of(const cJSON *message) {
    const cJSON *content = cJSON_GetObjectItemCaseSensitive(message, "content");
    return cJSON_IsArray(content) ? content->child : NULL;
}

static int take_marks_off_message(const cJSON *message, int is_shared) {
    cJSON *content = cJSON_GetObjectItemCaseSensitive(message, "content");
    cJSON *block = first_block_of(message);
    while (block != NULL) {
        cJSON *next = block->next;
        const char *seal = is_shared ? seal_of(block) : NULL;
        if (is_told_line(message, block) || (seal != NULL && is_sealed_by_own(block, seal))) {
            cJSON_Delete(cJSON_DetachItemViaPointer(content, block));
        } else if (is_shared && ((seal != NULL && !take_mark_off(block, seal)) ||
                                 (is_of_type(block, "tool_use") && !take_id_back(block, "id")) ||
                                 (is_of_type(block, "tool_result") && !take_id_back(block, "tool_use_id")))) {
            return 0;
        }
        block = next;
    }
    return 1;
}

int anthropic_take_marks_off(cJSON *request, int is_shared) {
    cJSON *messages = cJSON_GetObjectItemCaseSensitive(request, "messages");
    cJSON *message = cJSON_IsArray(messages) ? messages->child : NULL;
    while (message != NULL) {
        cJSON *next = message->next;
        int had_blocks = first_block_of(message) != NULL;
        if (!take_marks_off_message(message, is_shared)) {
            return 0;
        }
        if (had_blocks && first_block_of(message) == NULL) {
            cJSON_Delete(cJSON_DetachItemViaPointer(messages, message));
        }
        message = next;
    }
    return 1;
}
