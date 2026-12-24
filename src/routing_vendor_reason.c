#include "routing_vendor_reason.h"

#include <string.h>

#include "cJSON.h"
#include "routing_support.h"
#include "spisor/allocation.h"

#define MOST_REASON_BYTES 300

/** @implNote Google sends the error in a list to a request for a stream. */
static const char *message_in(const cJSON *body) {
    const cJSON *root = cJSON_IsArray(body) ? cJSON_GetArrayItem(body, 0) : body;
    const cJSON *error = cJSON_GetObjectItemCaseSensitive(root, "error");
    if (cJSON_IsString(error)) {
        return error->valuestring;
    }
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(cJSON_IsObject(error) ? error : root, "message"));
}

static int is_inside_a_character(char byte) {
    return ((unsigned char)byte & 0xc0) == 0x80;
}

/** The length to keep of a text, ending between two characters. */
static size_t kept_length(const char *text) {
    size_t length = strlen(text);
    if (length <= MOST_REASON_BYTES) {
        return length;
    }
    length = MOST_REASON_BYTES;
    while (length > 0 && is_inside_a_character(text[length])) {
        length--;
    }
    return length;
}

static void put_on_one_line(char *text) {
    for (; *text != '\0'; text++) {
        if ((unsigned char)*text < ' ' || *text == 0x7f) {
            *text = ' ';
        }
    }
}

char *routing_vendor_reason(const char *body) {
    cJSON *root = body == NULL ? NULL : cJSON_Parse(body);
    const char *message = message_in(root);
    char *reason = NULL;
    if (message != NULL) {
        size_t kept = kept_length(message);
        reason = routing_formatted("%.*s%s", (int)kept, message, message[kept] == '\0' ? "" : "...");
    }
    cJSON_Delete(root);
    if (reason != NULL) {
        put_on_one_line(reason);
    }
    if (reason != NULL && strspn(reason, " ") == strlen(reason)) {
        spisor_memory_release(reason);
        return NULL;
    }
    return reason;
}
