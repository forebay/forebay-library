#include "routing_servers.h"

#include "answer_storage.h"
#include "definition_support.h"
#include "routing_server_record.h"
#include "service_support.h"
#include "spisor/allocation.h"
#include "spisor/mutex.h"

#define KEEP_SHAPE SPISOR_SHAPE_THROUGH(forebay_keep_servers_argument, now)
#define KEEP_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_keep_servers_answer, storage)

/**
 * `learned` is what steps learned and the file may not say yet, `known` what the file said, NULL until it was
 * read; both objects of servers by model. `holders` counts who still uses the record: its host and each call that keeps it.
 */
struct forebay_servers {
    spisor_mutex lock;
    int holders;
    cJSON *learned;
    cJSON *known;
};

static void hold(forebay_servers *servers) {
    spisor_mutex_lock(&servers->lock);
    servers->holders++;
    spisor_mutex_unlock(&servers->lock);
}

/** Frees the record once nobody holds it any more. */
static void let_go(forebay_servers *servers) {
    spisor_mutex_lock(&servers->lock);
    int is_held = --servers->holders > 0;
    spisor_mutex_unlock(&servers->lock);
    if (!is_held) {
        cJSON_Delete(servers->learned);
        cJSON_Delete(servers->known);
        spisor_memory_release(servers);
    }
}

spisor_status routing_servers_open(void *context, forebay_servers **opened, spisor_refusal *refusal) {
    static const spisor_mutex unlocked = SPISOR_MUTEX_INIT;
    if (opened == NULL || *opened != NULL) {
        return spisor_refuse_shape(refusal, "routing's servers_open");
    }
    forebay_servers *servers = spisor_memory_allocate_zeroed(1, sizeof *servers);
    if (servers == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    servers->lock = unlocked;
    servers->holders = 1;
    servers->learned = cJSON_CreateObject();
    if (servers->learned == NULL) {
        routing_release_servers(context, servers);
        return SPISOR_OUT_OF_MEMORY;
    }
    *opened = servers;
    return SPISOR_OK;
}

void routing_release_servers(void *context, forebay_servers *servers) {
    (void)context;
    if (servers != NULL) {
        let_go(servers);
    }
}

/** Who served the model last: what was learned here, but for a choice made without a file that is known to name another by now. */
static const cJSON *last_of(const forebay_servers *servers, const char *model) {
    const cJSON *learned = routing_server_of(servers->learned, model);
    const cJSON *known = routing_server_of(servers->known, model);
    return learned == NULL || (known != NULL && routing_server_is_unread(learned)) ? known : learned;
}

int routing_servers_tell(forebay_servers *servers, const char *model, cJSON *call) {
    spisor_mutex_lock(&servers->lock);
    const cJSON *server = last_of(servers, model);
    cJSON *told = cJSON_Duplicate(server, 1);
    int is_known = server != NULL;
    int is_unread = servers->known == NULL;
    spisor_mutex_unlock(&servers->lock);
    return (!is_known || service_add(call, "servedBefore", told)) &&
           (!is_unread || cJSON_AddTrueToObject(call, "isRecordUnread") != NULL);
}

/** Puts the server in the place of an earlier one of its model and takes it over; 0, nothing changed, when memory runs out. */
static int put(cJSON *servers, const char *model, cJSON *server) {
    int is_put = cJSON_GetObjectItemCaseSensitive(servers, model) != NULL
                     ? cJSON_ReplaceItemInObjectCaseSensitive(servers, model, server)
                     : cJSON_AddItemToObject(servers, model, server);
    if (!is_put) {
        cJSON_Delete(server);
    }
    return is_put;
}

/** Whether a step that knew what the file says already learned of the model, and this one did not know it. */
static int is_known_better(const forebay_servers *servers, const forebay_server *learned) {
    const cJSON *before = routing_server_of(servers->learned, learned->model);
    return learned->is_unread && before != NULL && !routing_server_is_unread(before);
}

/** @implNote Learned even when the file is known to say so: another program may have written it since. */
int routing_servers_learn(forebay_servers *servers, const forebay_server *learned) {
    cJSON *server = routing_server_json(learned);
    if (server == NULL) {
        return 0;
    }
    spisor_mutex_lock(&servers->lock);
    int is_passed_over = is_known_better(servers, learned);
    int is_learned = is_passed_over || put(servers->learned, learned->model, server);
    spisor_mutex_unlock(&servers->lock);
    if (is_passed_over) {
        cJSON_Delete(server);
    }
    return is_learned;
}

static cJSON *learned_so_far(forebay_servers *servers) {
    spisor_mutex_lock(&servers->lock);
    cJSON *learned = cJSON_Duplicate(servers->learned, 1);
    spisor_mutex_unlock(&servers->lock);
    return learned;
}

/** Forgets what was handed to the file and is not `left` to write, but not what a step learned of a model meanwhile. */
static void forget_settled(cJSON *learned, const cJSON *handed, const cJSON *left) {
    const cJSON *server = NULL;
    cJSON_ArrayForEach(server, handed) {
        int is_left = cJSON_GetObjectItemCaseSensitive(left, server->string) != NULL;
        if (!is_left && cJSON_Compare(cJSON_GetObjectItemCaseSensitive(learned, server->string), server, 1)) {
            cJSON_DeleteItemFromObjectCaseSensitive(learned, server->string);
        }
    }
}

/** Takes over what the file says now, NULL when that could not be told, so that what it said before stands; whether it was ever told. */
static int take_in(forebay_servers *servers, cJSON *said, const cJSON *handed, const cJSON *left) {
    cJSON *before = NULL;
    spisor_mutex_lock(&servers->lock);
    if (said != NULL) {
        before = servers->known;
        servers->known = said;
    }
    forget_settled(servers->learned, handed, left);
    int is_read = servers->known != NULL;
    spisor_mutex_unlock(&servers->lock);
    cJSON_Delete(before);
    return is_read;
}

static spisor_status tell_unkept(const char *path, store_document_status status, const char *consequence, forebay_keep_servers_answer *answer) {
    const char *const parts[] = {"the file ", path, " ", store_document_problem(status), consequence, NULL};
    return forebay_storage_joined(&answer->storage, parts, &answer->unkept) ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}

/** Keeps `handed`, of which `left`, a copy, then holds what could not be written. */
static spisor_status keep(const forebay_keep_servers_argument *argument, const cJSON *handed, cJSON *left,
                          forebay_keep_servers_answer *answer) {
    cJSON *said = NULL;
    store_document_status status = routing_server_keep(argument->record_file, argument->now, left, &said);
    int is_read = take_in(argument->servers, said, handed, left);
    if (status == STORE_DOCUMENT_OUT_OF_MEMORY) {
        return SPISOR_OUT_OF_MEMORY;
    }
    const char *consequence = left->child != NULL ? ", so which provider served a model is not kept"
                                                  : ", so it is not known which provider served a model before";
    if (status != STORE_DOCUMENT_READY && tell_unkept(argument->record_file, status, consequence, answer) != SPISOR_OK) {
        return SPISOR_OUT_OF_MEMORY;
    }
    answer->is_read = is_read ? 1u : 0u;
    return SPISOR_OK;
}

spisor_status routing_keep_servers(void *context, const forebay_keep_servers_argument *argument, forebay_keep_servers_answer *answer,
                                   spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, KEEP_SHAPE) || !SPISOR_IS_EMPTY_ANSWER(answer, KEEP_ANSWER_SHAPE)) {
        return spisor_refuse_shape(refusal, "routing's keep_servers");
    }
    if (argument->servers == NULL || !forebay_is_text(argument->record_file)) {
        return forebay_refuse_member(refusal, "servers or record_file", "a record servers_open answered and the path of its file");
    }
    spisor_status status = forebay_check_exact_milliseconds(argument->now, "now", refusal);
    if (status != SPISOR_OK) {
        return status;
    }
    hold(argument->servers);
    cJSON *handed = learned_so_far(argument->servers);
    cJSON *left = cJSON_Duplicate(handed, 1);
    status = left == NULL ? SPISOR_OUT_OF_MEMORY : keep(argument, handed, left, answer);
    cJSON_Delete(left);
    cJSON_Delete(handed);
    let_go(argument->servers);
    return status;
}

void routing_release_keep_servers_answer(void *context, forebay_keep_servers_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, KEEP_ANSWER_SHAPE)) {
        forebay_storage_release(answer->storage);
        SPISOR_CLEAR_ANSWER(answer, KEEP_ANSWER_SHAPE);
    }
}
