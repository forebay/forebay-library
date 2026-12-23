#include "support.h"

#include "forebay/anthropic.h"
#include "forebay/gemini.h"
#include "forebay/openai.h"
#include "ir_json.h"
#include "json_of.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "spisor/json_allocation.h"

/**
 * @file
 * What the anthropic, openai and gemini services say they left out of a request, which responses' vectors hold for
 * their own service. Each request is read from IR JSON and written by every service; a body answer that ends at its
 * first shape is written as before and told nothing.
 */

typedef struct left_out_case {
    const char *label;
    const char *members;
    const char *anthropic;
    const char *openai;
    const char *gemini;
} left_out_case;

static const left_out_case CASES[] = {
    {"nothing to leave out", "\"maxTokens\":5,\"effort\":\"low\",\"extensions\":{\"mine\":1}", NULL, NULL, NULL},
    {"what only some have", "\"topK\":3,\"stopSequences\":[\"x\"],\"metadata\":{\"user_id\":\"u\"},"
     "\"thinking\":{\"enabled\":true,\"budgetTokens\":2000}", NULL, "thinking budget, top_k, metadata", "metadata"},
    {"empty and off", "\"stopSequences\":[],\"metadata\":null,\"thinking\":{\"enabled\":false}", NULL, NULL, NULL},
    {"a budget an effort takes the place of",
     "\"effort\":\"high\",\"thinking\":{\"enabled\":true,\"budgetTokens\":2000}", NULL, "thinking budget",
     "thinking budget"},
    {"the schema of the answer", "\"outputSchema\":{\"type\":\"object\"}", NULL, "the schema of the answer",
     "the schema of the answer"},
    {"what one vendor alone has",
     "\"extensions\":{\"$anthropic.extra\":{\"speed\":\"fast\"},\"$openai.extra\":{\"seed\":1},"
     "\"$gemini.extra\":{\"safetySettings\":[]},\"$anthropic.thinkingType\":\"adaptive\"}",
     "seed, safetySettings", "speed, safetySettings", "speed, seed"},
};

static const char ERROR_MARK[] =
    "{\"model\":\"m\",\"stream\":false,\"messages\":[{\"role\":\"user\",\"content\":[{\"kind\":\"tool_result\","
    "\"toolUseId\":\"t\",\"isError\":true,\"content\":[]}]}]}";
static const char NOTED_THINKING[] =
    "{\"model\":\"m\",\"stream\":false,\"messages\":[{\"role\":\"assistant\",\"content\":[{\"kind\":\"thinking\","
    "\"text\":\"\",\"signature\":\"$responses:{}\"},{\"kind\":\"text\",\"text\":\"a\"}]}]}";

static int is_told(const char *told, const char *expected) {
    return expected == NULL ? told == NULL : told != NULL && strcmp(told, expected) == 0;
}

#define CHECK_SERVICE(NAME)                                                                                            \
    static void check_##NAME(const char *label, const forebay_ir_request *request, const char *expected) {             \
        const forebay_##NAME##_definition *service = forebay_##NAME##_definition_of();                                 \
        forebay_##NAME##_encode_request_argument argument = SPISOR_INIT(forebay_##NAME##_encode_request_argument);     \
        forebay_##NAME##_body_answer whole = SPISOR_INIT(forebay_##NAME##_body_answer);                                \
        forebay_##NAME##_body_answer first = {0};                                                                      \
        first.size = (uint32_t)SPISOR_SHAPE_THROUGH(forebay_##NAME##_body_answer, storage);                            \
        argument.request = request;                                                                                    \
        if (service->encode_request(NULL, &argument, &whole, NULL) != SPISOR_OK || !is_told(whole.left_out, expected)) { \
            support_failf(label, #NAME " left out %s, not %s", whole.left_out == NULL ? "nothing" : whole.left_out,    \
                          expected == NULL ? "nothing" : expected);                                                    \
        }                                                                                                              \
        if (service->encode_request(NULL, &argument, &first, NULL) != SPISOR_OK || first.left_out != NULL ||           \
            first.length != whole.length) {                                                                            \
            support_fail(label, #NAME " did not write an answer of the first shape as the whole one");                 \
        }                                                                                                              \
        service->release_body(NULL, &whole);                                                                           \
        service->release_body(NULL, &first);                                                                           \
        if (whole.left_out != NULL) {                                                                                  \
            support_fail(label, #NAME " kept what it left out past the release");                                      \
        }                                                                                                              \
    }

CHECK_SERVICE(anthropic)
CHECK_SERVICE(openai)
CHECK_SERVICE(gemini)

static void check_request(const char *label, const char *text, const char *anthropic, const char *openai,
                          const char *gemini) {
    ir_json_arena arena = {NULL};
    forebay_ir_request request;
    cJSON *json = json_of((const uint8_t *)text, strlen(text));
    if (json == NULL || ir_json_read_request(json, &arena, &request) != SPISOR_OK) {
        support_fail(label, "the test's request cannot be read");
    } else {
        check_anthropic(label, &request, anthropic);
        check_openai(label, &request, openai);
        check_gemini(label, &request, gemini);
    }
    ir_json_arena_release(&arena);
    cJSON_Delete(json);
}

int main(void) {
    spisor_json_use_library_allocator();
    for (size_t index = 0; index < sizeof CASES / sizeof CASES[0]; index++) {
        char text[1024];
        snprintf(text, sizeof text, "{\"model\":\"m\",\"stream\":false,\"messages\":[],%s}", CASES[index].members);
        check_request(CASES[index].label, text, CASES[index].anthropic, CASES[index].openai, CASES[index].gemini);
    }
    check_request("an error mark", ERROR_MARK, NULL, "the error mark of a tool result",
                  "the error mark of a tool result");
    check_request("another service's note", NOTED_THINKING, "thinking of another model or account",
                  "thinking of another model or account", "thinking of another model or account");
    return support_summary("left_out_test");
}
