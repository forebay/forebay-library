#include "gemini_snake_case.h"

#include <string.h>

/** A member's two spellings, and the refusal of a body that holds both in one object. */
typedef struct spelling {
    const char *camel;
    const char *snake;
    wire_refusal_reason both;
} spelling;

static const spelling SPELLINGS[] = {
    {"systemInstruction",
     "system_instruction",
     {"a Gemini body holds both systemInstruction and system_instruction, its snake_case spelling",
      "send systemInstruction once, in one spelling"}},
    {"inlineData",
     "inline_data",
     {"a Gemini body holds both inlineData and inline_data, its snake_case spelling",
      "send inlineData once, in one spelling"}},
    {"fileData",
     "file_data",
     {"a Gemini body holds both fileData and file_data, its snake_case spelling",
      "send fileData once, in one spelling"}},
    {"mimeType",
     "mime_type",
     {"a Gemini body holds both mimeType and mime_type, its snake_case spelling",
      "send mimeType once, in one spelling"}},
    {"fileUri",
     "file_uri",
     {"a Gemini body holds both fileUri and file_uri, its snake_case spelling",
      "send fileUri once, in one spelling"}},
    {"functionCall",
     "function_call",
     {"a Gemini body holds both functionCall and function_call, its snake_case spelling",
      "send functionCall once, in one spelling"}},
    {"functionResponse",
     "function_response",
     {"a Gemini body holds both functionResponse and function_response, its snake_case spelling",
      "send functionResponse once, in one spelling"}},
    {"thoughtSignature",
     "thought_signature",
     {"a Gemini body holds both thoughtSignature and thought_signature, its snake_case spelling",
      "send thoughtSignature once, in one spelling"}},
    {"functionDeclarations",
     "function_declarations",
     {"a Gemini body holds both functionDeclarations and function_declarations, its snake_case spelling",
      "send functionDeclarations once, in one spelling"}},
    {"toolConfig",
     "tool_config",
     {"a Gemini body holds both toolConfig and tool_config, its snake_case spelling",
      "send toolConfig once, in one spelling"}},
    {"functionCallingConfig",
     "function_calling_config",
     {"a Gemini body holds both functionCallingConfig and function_calling_config, its snake_case spelling",
      "send functionCallingConfig once, in one spelling"}},
    {"allowedFunctionNames",
     "allowed_function_names",
     {"a Gemini body holds both allowedFunctionNames and allowed_function_names, its snake_case spelling",
      "send allowedFunctionNames once, in one spelling"}},
    {"generationConfig",
     "generation_config",
     {"a Gemini body holds both generationConfig and generation_config, its snake_case spelling",
      "send generationConfig once, in one spelling"}},
    {"maxOutputTokens",
     "max_output_tokens",
     {"a Gemini body holds both maxOutputTokens and max_output_tokens, its snake_case spelling",
      "send maxOutputTokens once, in one spelling"}},
    {"topP",
     "top_p",
     {"a Gemini body holds both topP and top_p, its snake_case spelling",
      "send topP once, in one spelling"}},
    {"topK",
     "top_k",
     {"a Gemini body holds both topK and top_k, its snake_case spelling",
      "send topK once, in one spelling"}},
    {"stopSequences",
     "stop_sequences",
     {"a Gemini body holds both stopSequences and stop_sequences, its snake_case spelling",
      "send stopSequences once, in one spelling"}},
    {"thinkingConfig",
     "thinking_config",
     {"a Gemini body holds both thinkingConfig and thinking_config, its snake_case spelling",
      "send thinkingConfig once, in one spelling"}},
    {"thinkingBudget",
     "thinking_budget",
     {"a Gemini body holds both thinkingBudget and thinking_budget, its snake_case spelling",
      "send thinkingBudget once, in one spelling"}},
    {"includeThoughts",
     "include_thoughts",
     {"a Gemini body holds both includeThoughts and include_thoughts, its snake_case spelling",
      "send includeThoughts once, in one spelling"}},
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

/** The spelling `key` is one of, NULL for a key the service does not respell. */
static const spelling *spelling_of(const char *key) {
    for (size_t index = 0; index < sizeof SPELLINGS / sizeof SPELLINGS[0]; index++) {
        if (strcmp(key, SPELLINGS[index].camel) == 0 || strcmp(key, SPELLINGS[index].snake) == 0) {
            return &SPELLINGS[index];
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

static gemini_respelling respell(cJSON *item, int to_snake, const wire_refusal_reason **both) {
    gemini_respelling result = GEMINI_RESPELLED_NOTHING;
    cJSON *child = NULL;
    cJSON_ArrayForEach(child, item) {
        const spelling *spelled = child->string == NULL ? NULL : spelling_of(child->string);
        const char *from = spelled == NULL ? NULL : to_snake ? spelled->camel : spelled->snake;
        const char *to = spelled == NULL ? NULL : to_snake ? spelled->snake : spelled->camel;
        if (from != NULL && strcmp(child->string, from) == 0) {
            if (cJSON_GetObjectItemCaseSensitive(item, to) != NULL) {
                *both = &spelled->both;
                return GEMINI_RESPELLING_BOTH_SPELLINGS;
            }
            if (!rename_member(child, to)) {
                return GEMINI_RESPELLING_OUT_OF_MEMORY;
            }
            result = GEMINI_RESPELLED;
        }
        if (child->string != NULL && is_owned_value(child->string)) {
            continue;
        }
        gemini_respelling inner = respell(child, to_snake, both);
        if (inner == GEMINI_RESPELLING_OUT_OF_MEMORY || inner == GEMINI_RESPELLING_BOTH_SPELLINGS) {
            return inner;
        }
        result = inner == GEMINI_RESPELLED ? GEMINI_RESPELLED : result;
    }
    return result;
}

gemini_respelling gemini_respell_to_camel_case(cJSON *body, const wire_refusal_reason **both) {
    return respell(body, 0, both);
}

gemini_respelling gemini_respell_to_snake_case(cJSON *body, const wire_refusal_reason **both) {
    return respell(body, 1, both);
}
