#include "gemini_snake_case.h"

#include <string.h>

typedef struct spelling {
    const char *camel;
    const char *snake;
} spelling;

static const spelling SPELLINGS[] = {
    {"systemInstruction", "system_instruction"},
    {"inlineData", "inline_data"},
    {"fileData", "file_data"},
    {"mimeType", "mime_type"},
    {"fileUri", "file_uri"},
    {"functionCall", "function_call"},
    {"functionResponse", "function_response"},
    {"thoughtSignature", "thought_signature"},
    {"functionDeclarations", "function_declarations"},
    {"toolConfig", "tool_config"},
    {"functionCallingConfig", "function_calling_config"},
    {"allowedFunctionNames", "allowed_function_names"},
    {"generationConfig", "generation_config"},
    {"maxOutputTokens", "max_output_tokens"},
    {"topP", "top_p"},
    {"topK", "top_k"},
    {"stopSequences", "stop_sequences"},
    {"thinkingConfig", "thinking_config"},
    {"thinkingBudget", "thinking_budget"},
    {"includeThoughts", "include_thoughts"},
};

/** The members whose values belong to a client or a schema, never respelled. */
static const char *const OWNED_VALUES[] = {"args", "response", "parameters", "parametersJsonSchema"};

static int is_owned_value(const char *key) {
    for (size_t index = 0; index < sizeof OWNED_VALUES / sizeof OWNED_VALUES[0]; index++) {
        if (strcmp(key, OWNED_VALUES[index]) == 0) {
            return 1;
        }
    }
    return 0;
}

/** The other spelling of `key` in the direction asked, NULL for a key the service does not respell. */
static const char *respelled(const char *key, int to_snake) {
    for (size_t index = 0; index < sizeof SPELLINGS / sizeof SPELLINGS[0]; index++) {
        if (strcmp(key, to_snake ? SPELLINGS[index].camel : SPELLINGS[index].snake) == 0) {
            return to_snake ? SPELLINGS[index].snake : SPELLINGS[index].camel;
        }
    }
    return NULL;
}

/** Gives a member a new key; 0 when memory runs out, the member then as it was. */
static int rename_member(cJSON *member, const char *key) {
    size_t length = strlen(key) + 1;
    char *copy = cJSON_malloc(length);
    if (copy == NULL) {
        return 0;
    }
    memcpy(copy, key, length);
    if ((member->type & cJSON_StringIsConst) == 0) {
        cJSON_free(member->string);
    }
    member->string = copy;
    member->type &= ~cJSON_StringIsConst;
    return 1;
}

static gemini_respelling respell(cJSON *item, int to_snake) {
    gemini_respelling result = GEMINI_RESPELLED_NOTHING;
    cJSON *child = NULL;
    cJSON_ArrayForEach(child, item) {
        const char *other = child->string == NULL ? NULL : respelled(child->string, to_snake);
        if (other != NULL && cJSON_GetObjectItemCaseSensitive(item, other) == NULL) {
            if (!rename_member(child, other)) {
                return GEMINI_RESPELLING_OUT_OF_MEMORY;
            }
            result = GEMINI_RESPELLED;
        }
        if (child->string != NULL && is_owned_value(child->string)) {
            continue;
        }
        gemini_respelling inner = respell(child, to_snake);
        if (inner == GEMINI_RESPELLING_OUT_OF_MEMORY) {
            return inner;
        }
        result = inner == GEMINI_RESPELLED ? GEMINI_RESPELLED : result;
    }
    return result;
}

gemini_respelling gemini_respell_to_camel_case(cJSON *body) {
    return respell(body, 0);
}

gemini_respelling gemini_respell_to_snake_case(cJSON *body) {
    return respell(body, 1);
}
