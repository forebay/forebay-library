#include "anthropic_estimate.h"

#include <math.h>
#include <string.h>

/** What the format itself takes, and the system prompt Anthropic adds to a request with tools. */
#define REQUEST_TOKENS 20
#define TOOLS_TOKENS 600
/** The most a picture takes, whatever its size, and what a document no byte of which is in the request counts as. */
#define PICTURE_TOKENS 4800
#define VALUE_TOKENS 3
#define LOWER_LETTERS_PER_TOKEN 3
#define UPPER_LETTERS_PER_TOKEN 2
#define SPACES_PER_TOKEN 4

static int is_lower(char letter) {
    return letter >= 'a' && letter <= 'z';
}

static int is_upper(char letter) {
    return letter >= 'A' && letter <= 'Z';
}

static double shares_of(size_t length, size_t share) {
    return (double)((length + share - 1) / share);
}

/** The tokens of the word at `*text`, one capital and small letters or capitals alone, moving past it. */
static double word_tokens(const char **text) {
    const char *start = *text;
    const char *end = start + 1;
    int is_small = is_lower(*start) || is_lower(start[1]);
    while (is_small ? is_lower(*end) : is_upper(*end) && !is_lower(end[1])) {
        end++;
    }
    *text = end;
    return shares_of((size_t)(end - start), is_small ? LOWER_LETTERS_PER_TOKEN : UPPER_LETTERS_PER_TOKEN);
}

/** The tokens of the spaces at `*text`, moving past them; one before a letter belongs to the word. */
static double space_tokens(const char **text) {
    size_t length = strspn(*text, " ");
    *text += length;
    return length == 1 && (is_lower(**text) || is_upper(**text)) ? 0 : shares_of(length, SPACES_PER_TOKEN);
}

/** The tokens of the character of several bytes at `*text`, moving past it: one fewer than its bytes. */
static double wide_tokens(const char **text) {
    size_t length = 1;
    while (((unsigned char)(*text)[length] & 0xC0) == 0x80) {
        length++;
    }
    *text += length;
    return length == 1 ? 1 : (double)(length - 1);
}

static double text_tokens(const char *text) {
    double tokens = 0;
    while (*text != '\0') {
        if (is_lower(*text) || is_upper(*text)) {
            tokens += word_tokens(&text);
        } else if (*text == ' ') {
            tokens += space_tokens(&text);
        } else if ((unsigned char)*text >= 0x80) {
            tokens += wide_tokens(&text);
        } else {
            tokens += 1;
            text++;
        }
    }
    return tokens;
}

static const char *text_member(const cJSON *object, const char *name) {
    const char *text = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, name));
    return text == NULL ? "" : text;
}

/** @implNote A document's pages cannot be counted here: its base64 is longer than the tokens of its text and pages. */
static double source_tokens(const cJSON *block, const cJSON *source) {
    if (strcmp(text_member(block, "type"), "document") == 0) {
        return fmax(PICTURE_TOKENS, (double)strlen(text_member(source, "data")));
    }
    return PICTURE_TOKENS;
}

/** The source of a block that is a picture or a document in no readable text, or NULL. */
static const cJSON *opaque_source(const cJSON *block) {
    const cJSON *source = cJSON_GetObjectItemCaseSensitive(block, "source");
    const char *type = text_member(source, "type");
    int is_opaque = strcmp(type, "base64") == 0 || strcmp(type, "url") == 0 || strcmp(type, "file") == 0;
    return cJSON_IsObject(source) && is_opaque ? source : NULL;
}

/** Whether a member takes no token: the names of the call, and a thinking block's signature. */
static int is_uncounted(const char *name) {
    static const char *const names[] = {"model", "metadata", "signature"};
    for (size_t index = 0; index < sizeof names / sizeof names[0]; index++) {
        if (strcmp(names[index], name) == 0) {
            return 1;
        }
    }
    return 0;
}

static double value_tokens(const cJSON *value);

static double members_tokens(const cJSON *value) {
    const cJSON *opaque = opaque_source(value);
    double tokens = opaque == NULL ? 0 : source_tokens(value, opaque);
    const cJSON *member = NULL;
    cJSON_ArrayForEach(member, value) {
        if (member != opaque && !(member->string != NULL && cJSON_IsString(member) && is_uncounted(member->string))) {
            tokens += value_tokens(member) + (member->string == NULL ? 0 : text_tokens(member->string));
        }
    }
    return tokens;
}

static double number_tokens(double number) {
    double digits = number == 0 ? 1 : floor(log10(fabs(number))) + 2;
    return number == floor(number) && digits > 0 && digits < 20 ? digits : 20;
}

static double value_tokens(const cJSON *value) {
    if (cJSON_IsString(value)) {
        return VALUE_TOKENS + text_tokens(value->valuestring);
    }
    if (cJSON_IsNumber(value)) {
        return VALUE_TOKENS + number_tokens(value->valuedouble);
    }
    return VALUE_TOKENS + members_tokens(value);
}

double anthropic_estimated_tokens(const cJSON *request) {
    int has_tools = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(request, "tools")) > 0;
    return REQUEST_TOKENS + (has_tools ? TOOLS_TOKENS : 0) + members_tokens(request);
}
