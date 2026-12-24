#include "responses_call.h"

#include "allocation.h"
#include "allocation_failure.h"
#include "spisor/json_allocation.h"

/**
 * @file
 * Fails every allocation of each responses vector's call, one at a time and from that one on, and requires each failure to
 * answer OUT_OF_MEMORY with every block released and the answer empty, or, where the failed allocation was not one the
 * call needed, the answer it gives without one; a vector the service refuses answers its refusal instead. A stream
 * feed that answers OUT_OF_MEMORY is fed again, since the header says it leaves its handle as it was, so a single
 * failure must still give the whole stream.
 */

#define ATTEMPT_LIMIT 100000

/** One failing call: 1 to go on with the next allocation, 0 once the call ran whole or failed a check. */
static int fail_once(const responses_direction *direction, const responses_input *input, const cJSON *expected,
                     const char *label, allocation_failure_mode mode, uint64_t attempt) {
    responses_answer answer;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    responses_start_answer(direction, &answer);
    int64_t baseline = spisor_memory_live_blocks();
    fail_allocation(mode, attempt);
    spisor_status status = direction->call(input, &answer, &refusal);
    int failed = spisor_memory_failed();
    spisor_memory_fail_at(0);
    int refused = expected == NULL && status == SPISOR_MALFORMED && refusal.detail != NULL &&
                  responses_answer_is_blank(&answer, direction->answer_size);
    int answered = empty_unless_answered(status, &answer, direction->answer_size) == SPISOR_OUT_OF_MEMORY ||
                   refused || (expected != NULL && status == SPISOR_OK && direction->matches(&answer, expected));
    direction->release(&answer);
    responses_definition()->release_refusal(NULL, &refusal);
    int64_t leaked = spisor_memory_live_blocks() - baseline;
    if (leaked != 0 || !answered) {
        support_failf(label, "failing allocation %llu answered %d, leaving %lld blocks", (unsigned long long)attempt,
                      (int)status, (long long)leaked);
        return 0;
    }
    return failed;
}

static void every_failure_of_vector(const char *path, allocation_failure_mode mode) {
    cJSON *vector = spisor_vector_read(path);
    const cJSON *input_json = cJSON_GetObjectItemCaseSensitive(vector, "input");
    const cJSON *output = cJSON_GetObjectItemCaseSensitive(vector, "output");
    const responses_direction *direction = responses_direction_of(vector);
    char label[1100];
    snprintf(label, sizeof label, "%s%s", path, allocation_failure_mode_name(mode));
    responses_input input = {0};
    if (input_json == NULL || (output == NULL && !responses_vector_is_refused(vector)) || direction == NULL) {
        support_fail(path, "not a vector with an input, an output and a direction this service has");
    } else if (!direction->read_input(input_json, &input)) {
        support_fail(label, "the input is not one the test reads");
    } else {
        uint64_t attempt = 1;
        while (attempt < ATTEMPT_LIMIT && fail_once(direction, &input, output, label, mode, attempt)) {
            attempt++;
        }
        if (attempt == 1) {
            support_fail(label, "no allocation was ever failed, so nothing was checked");
        }
    }
    responses_input_release(&input);
    cJSON_Delete(vector);
}

static void every_failure_of_the_vectors(allocation_failure_mode mode) {
    char *list = support_read_text(RESPONSES_VECTOR_LIST);
    if (list == NULL) {
        support_fail("vector list", RESPONSES_VECTOR_LIST);
        return;
    }
    for (char *line = strtok(list, "\r\n"); line != NULL; line = strtok(NULL, "\r\n")) {
        every_failure_of_vector(line, mode);
    }
    free(list);
}

int main(void) {
    spisor_json_use_library_allocator();
    in_every_failure_mode(every_failure_of_the_vectors);
    return support_summary("responses_out_of_memory_test");
}
