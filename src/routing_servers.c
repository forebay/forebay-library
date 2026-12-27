#include "routing_servers.h"

#include "answer_storage.h"
#include "definition_support.h"
#include "routing_server_record.h"
#include "service_support.h"
#include "spisor/allocation.h"
#include "spisor/mutex.h"

#define KEEP_SHAPE SPISOR_SHAPE_THROUGH(forebay_keep_servers_argument, record_file)
#define KEEP_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_keep_servers_answer, storage)

/** `learned` is what steps learned and the file may not say yet, `known` what the file said; both objects of servers by model. */
struct forebay_servers {
    spisor_mutex lock;
    cJSON *learned;
    cJSON *known;
};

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
        cJSON_Delete(servers->learned);
        cJSON_Delete(servers->known);
        spisor_memory_release(servers);
    }
}

int routing_servers_tell(forebay_servers *servers, const char *model, cJSON *call) {
    spisor_mutex_lock(&servers->lock);
    const cJSON *learned = routing_server_of(servers->learned, model);
    const cJSON *server = learned != NULL ? learned : routing_server_of(servers->known, model);
    cJSON *told = cJSON_Duplicate(server, 1);
    int is_known = server != NULL;
    spisor_mutex_unlock(&servers->lock);
    return !is_known || service_add(call, "servedBefore", told);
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

/** @implNote Learned even when the file is known to say so: another program may have written it since. */
int routing_servers_learn(forebay_servers *servers, const forebay_server *learned) {
    cJSON *server = routing_server_json(learned->provider, learned->plugin);
    if (server == NULL) {
        return 0;
    }
    spisor_mutex_lock(&servers->lock);
    int is_learned = put(servers->learned, learned->model, server);
    spisor_mutex_unlock(&servers->lock);
    return is_learned;
}

static cJSON *learned_so_far(forebay_servers *servers) {
    spisor_mutex_lock(&servers->lock);
    cJSON *learned = cJSON_Duplicate(servers->learned, 1);
    spisor_mutex_unlock(&servers->lock);
    return learned;
}

/** Forgets what was kept, but not what a step learned of a model meanwhile. */
static void forget_kept(cJSON *learned, const cJSON *kept) {
    const cJSON *server = NULL;
    cJSON_ArrayForEach(server, kept) {
        if (cJSON_Compare(cJSON_GetObjectItemCaseSensitive(learned, server->string), server, 1)) {
            cJSON_DeleteItemFromObjectCaseSensitive(learned, server->string);
        }
    }
}

/** Takes over what the file says now, NULL when that could not be told, so that what it said before stands. */
static void take_in(forebay_servers *servers, cJSON *said, const cJSON *kept) {
    cJSON *before = NULL;
    spisor_mutex_lock(&servers->lock);
    if (said != NULL) {
        before = servers->known;
        servers->known = said;
    }
    forget_kept(servers->learned, kept);
    spisor_mutex_unlock(&servers->lock);
    cJSON_Delete(before);
}

static spisor_status tell_unkept(const char *path, store_document_status status, const char *consequence, forebay_keep_servers_answer *answer) {
    const char *const parts[] = {"the file ", path, " ", store_document_problem(status), consequence, NULL};
    return forebay_storage_joined(&answer->storage, parts, &answer->unkept) ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}

static spisor_status keep(const forebay_keep_servers_argument *argument, const cJSON *learned, forebay_keep_servers_answer *answer) {
    cJSON *said = NULL;
    store_document_status status = routing_server_keep(argument->record_file, learned, &said);
    take_in(argument->servers, said, status == STORE_DOCUMENT_READY ? learned : NULL);
    if (status == STORE_DOCUMENT_READY || status == STORE_DOCUMENT_OUT_OF_MEMORY) {
        return status == STORE_DOCUMENT_READY ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
    }
    return tell_unkept(argument->record_file, status,
                       learned->child != NULL ? ", so which provider served a model is not kept"
                                              : ", so it is not known which provider served a model before",
                       answer);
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
    cJSON *learned = learned_so_far(argument->servers);
    spisor_status status = learned == NULL ? SPISOR_OUT_OF_MEMORY : keep(argument, learned, answer);
    cJSON_Delete(learned);
    return status;
}

void routing_release_keep_servers_answer(void *context, forebay_keep_servers_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, KEEP_ANSWER_SHAPE)) {
        forebay_storage_release(answer->storage);
        SPISOR_CLEAR_ANSWER(answer, KEEP_ANSWER_SHAPE);
    }
}
