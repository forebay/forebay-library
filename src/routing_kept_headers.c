#include "routing_kept_headers.h"

#include <stdio.h>
#include <string.h>

#include "answer_storage.h"
#include "ascii_case.h"
#include "definition_support.h"
#include "naula/json.h"
#include "routing_kept_record.h"

#define KEEP_SHAPE SPISOR_SHAPE_THROUGH(forebay_keep_headers_argument, login)
#define KEEP_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_keep_headers_answer, storage)
#define KEPT_SHAPE SPISOR_SHAPE_THROUGH(forebay_kept_headers_argument, record_file)
#define KEPT_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_kept_headers_answer, storage)

static int carries_credential(const char *name) {
    static const char *const names[] = {"authorization", "proxy-authorization", "cookie", "set-cookie", "x-api-key"};
    return ascii_is_one_of_ignoring_case(name, names, sizeof names / sizeof *names);
}

static spisor_status refuse_credential(const char *name, spisor_refusal *refusal) {
    char detail[120];
    char fix[120];
    snprintf(detail, sizeof detail, "the header %.40s carries a credential", name);
    snprintf(fix, sizeof fix, "take %.40s out of names", name);
    return spisor_refuse_as(refusal, SPISOR_REFUSED, detail, fix);
}

static spisor_status check_names(const forebay_keep_headers_argument *argument, spisor_refusal *refusal) {
    if (argument->names == NULL && argument->name_count > 0) {
        return forebay_refuse_member(refusal, "names", "as many names as name_count says");
    }
    for (size_t index = 0; index < argument->name_count; index++) {
        if (!forebay_is_text(argument->names[index])) {
            return forebay_refuse_member(refusal, "names", "names of headers");
        }
        if (carries_credential(argument->names[index])) {
            return refuse_credential(argument->names[index], refusal);
        }
    }
    return SPISOR_OK;
}

static spisor_status check_keep(const forebay_keep_headers_argument *argument, spisor_refusal *refusal) {
    if (!forebay_is_text(argument->record_file) || !forebay_is_text(argument->door)) {
        return forebay_refuse_member(refusal, "record_file or door", "the path of the record and the text the door drew as it started");
    }
    spisor_status status = forebay_check_exact_milliseconds(argument->now, "now", refusal);
    if (status == SPISOR_OK) {
        status = check_names(argument, refusal);
    }
    if (status == SPISOR_OK) {
        status = forebay_check_pairs(argument->headers, argument->header_count, "headers", "header_count", refusal);
    }
    return status;
}

static spisor_status tell_unkept(const char *path, store_document_status status, forebay_keep_headers_answer *answer) {
    const char *const parts[] = {"the file ", path, " ", store_document_problem(status), ", so what a reply told was not kept in it", NULL};
    return forebay_storage_joined(&answer->storage, parts, &answer->unkept) ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}

spisor_status routing_keep_headers(void *context, const forebay_keep_headers_argument *argument,
                                   forebay_keep_headers_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, KEEP_SHAPE) || !SPISOR_IS_EMPTY_ANSWER(answer, KEEP_ANSWER_SHAPE)) {
        return spisor_refuse_shape(refusal, "routing's keep_headers");
    }
    spisor_status checked = check_keep(argument, refusal);
    if (checked != SPISOR_OK) {
        return checked;
    }
    store_document_status status = routing_kept_record_keep(argument);
    if (status == STORE_DOCUMENT_READY || status == STORE_DOCUMENT_OUT_OF_MEMORY) {
        return status == STORE_DOCUMENT_READY ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
    }
    return tell_unkept(argument->record_file, status, answer);
}

/** What the header's text is, and its number for one that is a number; 0 when memory runs out. */
static int read_form(forebay_kept_header *header) {
    cJSON *value = NULL;
    const char *reason = NULL;
    naula_status status = naula_json_parse((const uint8_t *)header->text, strlen(header->text), &value, &reason);
    if (cJSON_IsNumber(value) && forebay_is_finite(value->valuedouble)) {
        header->form = FOREBAY_KEPT_NUMBER;
        header->number = value->valuedouble;
    } else if (value != NULL && !cJSON_IsNumber(value)) {
        header->form = FOREBAY_KEPT_JSON;
    }
    cJSON_Delete(value);
    return status != NAULA_OUT_OF_MEMORY;
}

/** Fills the headers of a record; 0 when memory runs out. */
static int fill_kept(const cJSON *entries, forebay_kept_headers_answer *answer) {
    size_t count = (size_t)cJSON_GetArraySize(entries);
    forebay_kept_header *headers = forebay_storage_array(&answer->storage, count, sizeof *headers);
    const cJSON *entry = NULL;
    if (headers == NULL) {
        return count == 0;
    }
    cJSON_ArrayForEach(entry, entries) {
        forebay_kept_header *header = &headers[answer->header_count];
        const char *value = routing_kept_record_value(entry, &header->kept_at);
        if (value == NULL) {
            continue;
        }
        if (!forebay_storage_text(&answer->storage, entry->string, &header->name) ||
            !forebay_storage_text(&answer->storage, value, &header->text) || !read_form(header)) {
            return 0;
        }
        answer->header_count++;
    }
    answer->headers = answer->header_count == 0 ? NULL : headers;
    answer->state = answer->header_count == 0 ? FOREBAY_KEPT_NOTHING_KNOWN : FOREBAY_KEPT_KNOWN;
    return 1;
}

spisor_status routing_kept_headers(void *context, const forebay_kept_headers_argument *argument,
                                   forebay_kept_headers_answer *answer, spisor_refusal *refusal) {
    cJSON *document = NULL;
    if (argument == NULL || !spisor_has_shape(argument->size, KEPT_SHAPE) ||
        !SPISOR_IS_EMPTY_COUNTED_ANSWER(answer, KEPT_ANSWER_SHAPE, answer->header_count)) {
        return spisor_refuse_shape(refusal, "routing's kept_headers");
    }
    if (!forebay_is_text(argument->record_file)) {
        return forebay_refuse_member(refusal, "record_file", "the path keep_headers was given");
    }
    store_document_status status = routing_kept_record_read(argument->record_file, &document);
    if (status == STORE_DOCUMENT_UNUSABLE) {
        answer->state = FOREBAY_KEPT_RECORD_UNREADABLE;
    } else if (status == STORE_DOCUMENT_OUT_OF_MEMORY || !fill_kept(routing_kept_record_entries(document), answer)) {
        routing_release_kept_headers_answer(context, answer);
        status = STORE_DOCUMENT_OUT_OF_MEMORY;
    }
    cJSON_Delete(document);
    return status == STORE_DOCUMENT_OUT_OF_MEMORY ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

void routing_release_keep_headers_answer(void *context, forebay_keep_headers_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, KEEP_ANSWER_SHAPE)) {
        forebay_storage_release(answer->storage);
        SPISOR_CLEAR_ANSWER(answer, KEEP_ANSWER_SHAPE);
    }
}

void routing_release_kept_headers_answer(void *context, forebay_kept_headers_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, KEPT_ANSWER_SHAPE)) {
        forebay_storage_release(answer->storage);
        SPISOR_CLEAR_ANSWER(answer, KEPT_ANSWER_SHAPE);
    }
}
