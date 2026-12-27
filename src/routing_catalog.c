#include "routing_catalog.h"

#include <string.h>

#include "answer_storage.h"
#include "definition_support.h"
#include "model_id.h"
#include "routing_arguments.h"
#include "routing_catalog_state.h"
#include "routing_limits.h"
#include "routing_served_entries.h"
#include "spisor/allocation.h"

#define OPEN_SHAPE SPISOR_SHAPE_THROUGH(forebay_catalog_open_argument, settings)
#define OPEN_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_catalog_open_answer, storage)
#define EVENT_SHAPE SPISOR_SHAPE_THROUGH(forebay_catalog_event_argument, timer)
#define EVENT_SETTINGS_SHAPE SPISOR_SHAPE_THROUGH(forebay_catalog_event_argument, settings)
#define EVENT_UNREAD_SHAPE SPISOR_SHAPE_THROUGH(forebay_catalog_event_argument, settings_unread)
#define EVENT_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_catalog_event_answer, storage)
#define READ_SHAPE SPISOR_SHAPE_THROUGH(forebay_catalog_read_argument, catalog)
#define READ_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_catalog_read_answer, storage)
#define READ_SERVED_SHAPE SPISOR_SHAPE_THROUGH(forebay_catalog_read_answer, served_entry_count)
#define PROFILE_DEFAULTS_SHAPE SPISOR_SHAPE_THROUGH(forebay_routing_profile, default_output)

#define CATALOG_RULE "a catalog catalog_open answered"

static const char NO_MODELS_WARNING[] = "a provider answered no models: ";
static const char NONE_RUNS_WARNING[] =
    "no provider is running: a request goes to the upstream only while the user mapped no model and no provider was "
    "offered since the start, and is answered with an error otherwise";

void routing_release_catalog(void *context, forebay_catalog *catalog) {
    (void)context;
    if (catalog == NULL) {
        return;
    }
    routing_catalog_free_list(catalog->kept);
    routing_catalog_free_list(catalog->gone);
    routing_catalog_free_round(catalog->round);
    cJSON_Delete(catalog->map);
    cJSON_Delete(catalog->unreadable);
    cJSON_Delete(catalog->profile);
    cJSON_Delete(catalog->settings);
    cJSON_Delete(catalog->declined);
    cJSON_Delete(catalog->doubt);
    cJSON_Delete(catalog->contested);
    spisor_memory_release(catalog);
}

/** The profile members a read's entries need: its size, through its defaults at most, and the defaults it reaches. */
static forebay_routing_profile defaults_of(const forebay_routing_profile *profile) {
    forebay_routing_profile defaults = SPISOR_INIT(forebay_routing_profile);
    if (spisor_has_shape(profile->size, PROFILE_DEFAULTS_SHAPE)) {
        defaults.default_context = profile->default_context;
        defaults.default_output = profile->default_output;
    } else {
        defaults.size = (uint32_t)offsetof(forebay_routing_profile, default_context);
    }
    return defaults;
}

static int is_open_argument(const forebay_catalog_open_argument *argument) {
    return forebay_is_finite(argument->now) && routing_is_profile(argument->profile, 1) &&
           argument->settings != NULL && argument->settings->kind == SPISOR_VALUE_RECORD;
}

static int fill_period(double now, forebay_catalog_open_answer *answer) {
    forebay_limits_answer limits = SPISOR_INIT(forebay_limits_answer);
    forebay_catalog_timer *timer = forebay_storage_array(&answer->storage, 1, sizeof *timer);
    if (timer == NULL) {
        return 0;
    }
    routing_read_limits(&limits);
    timer->change = FOREBAY_CATALOG_SET;
    timer->kind = FOREBAY_CATALOG_PERIOD;
    timer->due = now + (double)limits.refresh_every_milliseconds;
    answer->timers = timer;
    answer->timer_count = 1;
    return 1;
}

spisor_status routing_catalog_open(void *context, const forebay_catalog_open_argument *argument,
                                   forebay_catalog_open_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, OPEN_SHAPE) ||
        !SPISOR_IS_EMPTY_COUNTED_ANSWER(answer, OPEN_ANSWER_SHAPE, answer->timer_count) || answer->catalog != NULL) {
        return spisor_refuse_shape(refusal, "routing's catalog_open");
    }
    if (!is_open_argument(argument)) {
        return forebay_refuse_member(refusal, "now, the profile or settings",
                                     "a finite now, a profile with its tier members and a settings record");
    }
    forebay_catalog *catalog = spisor_memory_allocate_zeroed(1, sizeof *catalog);
    if (catalog == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    catalog->defaults = defaults_of(argument->profile);
    catalog->profile = routing_profile_json(argument->profile);
    spisor_status status = forebay_json_of_member(argument->settings, "settings", &catalog->settings, refusal);
    if (status == SPISOR_OK && (catalog->profile == NULL || !fill_period(argument->now, answer))) {
        status = SPISOR_OUT_OF_MEMORY;
    }
    if (status != SPISOR_OK) {
        routing_release_catalog(NULL, catalog);
        forebay_storage_release(answer->storage);
        SPISOR_CLEAR_ANSWER(answer, OPEN_ANSWER_SHAPE);
        return status;
    }
    answer->catalog = catalog;
    return SPISOR_OK;
}

/** Whether `count` texts at a present array are each set and none of them twice. */
static int is_list(const char *const *texts, size_t count) {
    if (!routing_are_texts(texts, count)) {
        return 0;
    }
    for (size_t index = 0; index < count; index++) {
        for (size_t earlier = 0; earlier < index; earlier++) {
            if (strcmp(texts[earlier], texts[index]) == 0) {
                return 0;
            }
        }
    }
    return 1;
}

static int is_kind(const forebay_catalog_event_argument *event) {
    return event->kind >= FOREBAY_CATALOG_READ && event->kind <= FOREBAY_CATALOG_MODEL_GONE &&
           forebay_is_finite(event->now);
}

static spisor_status check_answered(const forebay_catalog_event_argument *event, spisor_refusal *refusal) {
    if (event->implementation == NULL) {
        return forebay_refuse_member(refusal, "implementation", "an implementation whose ask the round awaits");
    }
    if (event->failed && event->message == NULL) {
        return forebay_refuse_member(refusal, "message", "the failure's text, for a failed answer");
    }
    if (!event->failed && event->models != NULL && event->models->provider != NULL &&
        !model_id_is_provider_name(event->models->provider)) {
        return forebay_refuse_member(refusal, "the provider's name", "one without : and /, which part it from its model in an id");
    }
    if (!event->failed && (event->models == NULL || !routing_is_catalog(event->models, 1))) {
        return forebay_refuse_member(refusal, "models", "a complete catalog provider, for an answer that did not fail");
    }
    return SPISOR_OK;
}

static spisor_status check_event(const forebay_catalog_event_argument *event, spisor_refusal *refusal) {
    if (event->catalog == NULL) {
        return forebay_refuse_member(refusal, "catalog", CATALOG_RULE);
    }
    if (!is_kind(event)) {
        return forebay_refuse_member(refusal, "kind or now", "a forebay_catalog_event_kind at a finite now");
    }
    if (!is_list(event->implementations, event->implementation_count)) {
        return forebay_refuse_member(refusal, "implementations", "a list naming each implementation once");
    }
    if (event->kind == FOREBAY_CATALOG_ANSWERED) {
        spisor_status status = check_answered(event, refusal);
        if (status != SPISOR_OK) {
            routing_catalog_settle_malformed(event->catalog, event);
        }
        return status;
    }
    if (event->kind == FOREBAY_CATALOG_TIMER && event->timer != FOREBAY_CATALOG_ROUND_CLOSE &&
        event->timer != FOREBAY_CATALOG_PERIOD) {
        return forebay_refuse_member(refusal, "timer", "a forebay_catalog_timer_kind");
    }
    return SPISOR_OK;
}

static const spisor_value *settings_of(const forebay_catalog_event_argument *event) {
    return event->kind == FOREBAY_CATALOG_READ && spisor_has_shape(event->size, EVENT_SETTINGS_SHAPE) ? event->settings : NULL;
}

/** Why the settings cannot be read now, NULL for a READ that says they can and for any other event. */
static const char *unread_of(const forebay_catalog_event_argument *event) {
    return event->kind == FOREBAY_CATALOG_READ && spisor_has_shape(event->size, EVENT_UNREAD_SHAPE) ? event->settings_unread : NULL;
}

/** Takes what the event says of the settings as they are now, unless it hands the ones passed over again; 0 out of memory. */
static int read_doubt(const forebay_catalog_event_argument *event, int is_declined, catalog_prepared *prepared) {
    const char *unread = unread_of(event);
    prepared->has_doubt_news = unread != NULL || !is_declined;
    prepared->doubt = unread == NULL ? NULL : cJSON_CreateString(unread);
    return unread == NULL || prepared->doubt != NULL;
}

/** The event's settings when they are news to the catalog, in the prepared ones, NULL else, and what it says of them. */
static spisor_status read_settings(const forebay_catalog_event_argument *event, catalog_prepared *prepared, spisor_refusal *refusal) {
    const spisor_value *given = settings_of(event);
    const forebay_catalog *catalog = event->catalog;
    cJSON **settings = &prepared->settings;
    if (given == NULL) {
        return unread_of(event) == NULL || read_doubt(event, 0, prepared) ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
    }
    if (given->kind != SPISOR_VALUE_RECORD) {
        return forebay_refuse_member(refusal, "settings", "a settings record, or NULL for no news");
    }
    spisor_status status = forebay_json_of_member(given, "settings", settings, refusal);
    int is_declined = catalog->declined != NULL && cJSON_Compare(*settings, catalog->declined, 1);
    if (status == SPISOR_OK && (is_declined || cJSON_Compare(*settings, catalog->settings, 1))) {
        cJSON_Delete(*settings);
        *settings = NULL;
    }
    return status == SPISOR_OK && !read_doubt(event, is_declined, prepared) ? SPISOR_OUT_OF_MEMORY : status;
}

/** Allocates all the event needs, the log lines included; OUT_OF_MEMORY with what it took left in `prepared`. */
static spisor_status prepare(const forebay_catalog *catalog, const catalog_plan *plan,
                             const forebay_catalog_event_argument *event, catalog_prepared *prepared, cJSON *log) {
    if (log == NULL || (plan->warns_failure && !routing_catalog_warn(log, NO_MODELS_WARNING, event->message))) {
        return SPISOR_OUT_OF_MEMORY;
    }
    if (plan->warns_none_runs && !routing_catalog_warn(log, NONE_RUNS_WARNING, "")) {
        return SPISOR_OUT_OF_MEMORY;
    }
    if (plan->starts) {
        prepared->round = routing_catalog_new_round(catalog->round, event);
        if (prepared->round == NULL) {
            return SPISOR_OUT_OF_MEMORY;
        }
    }
    if (plan->stores) {
        prepared->kept = routing_catalog_new_kept(event->implementation, event->models);
        if (prepared->kept == NULL || !routing_catalog_note_contested(catalog, prepared, log)) {
            return SPISOR_OUT_OF_MEMORY;
        }
    }
    if (!plan->derives) {
        return SPISOR_OK;
    }
    return routing_catalog_derive(catalog, routing_catalog_acted_round(catalog, prepared), prepared, log);
}

static void discard(catalog_prepared *prepared) {
    routing_catalog_free_round(prepared->round);
    routing_catalog_free_kept(prepared->kept);
    cJSON_Delete(prepared->map);
    cJSON_Delete(prepared->unreadable);
    cJSON_Delete(prepared->settings);
    cJSON_Delete(prepared->declined);
    cJSON_Delete(prepared->contested);
    cJSON_Delete(prepared->doubt);
}

static int is_empty_event_answer(const forebay_catalog_event_answer *answer) {
    return SPISOR_IS_EMPTY_COUNTED_ANSWER(answer, EVENT_ANSWER_SHAPE,
                                          answer->ask_count | answer->timer_count | answer->released_count |
                                              answer->log_count);
}

spisor_status routing_catalog_event(void *context, const forebay_catalog_event_argument *argument,
                                    forebay_catalog_event_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, EVENT_SHAPE) || !is_empty_event_answer(answer)) {
        return spisor_refuse_shape(refusal, "routing's catalog_event");
    }
    catalog_plan plan;
    spisor_status status = check_event(argument, refusal);
    catalog_prepared prepared = {0};
    if (status == SPISOR_OK) {
        status = routing_catalog_decide(argument->catalog, argument, &plan, refusal);
    }
    if (status == SPISOR_OK) {
        status = read_settings(argument, &prepared, refusal);
    }
    if (status != SPISOR_OK) {
        discard(&prepared);
        return status;
    }
    if (prepared.settings != NULL) {
        routing_catalog_decide_settings(argument->catalog, argument, &plan);
    }
    cJSON *log = cJSON_CreateArray();
    status = prepare(argument->catalog, &plan, argument, &prepared, log);
    if (status == SPISOR_OK &&
        !routing_catalog_fill_answer(argument->catalog, &plan, argument, &prepared, log, answer)) {
        status = SPISOR_OUT_OF_MEMORY;
    }
    if (status == SPISOR_OK) {
        routing_catalog_commit(argument->catalog, &plan, &prepared);
    } else {
        forebay_storage_release(answer->storage);
        SPISOR_CLEAR_ANSWER(answer, EVENT_ANSWER_SHAPE);
    }
    discard(&prepared);
    cJSON_Delete(log);
    return status;
}

static size_t read_answer_shape(const forebay_catalog_read_answer *answer) {
    return spisor_has_shape(answer->size, READ_SERVED_SHAPE) ? READ_SERVED_SHAPE : READ_ANSWER_SHAPE;
}

/** How many served entries an answer already counts, 0 for one whose size stops short of them. */
static size_t served_held(const forebay_catalog_read_answer *answer) {
    return read_answer_shape(answer) == READ_ANSWER_SHAPE ? 0 : answer->served_entry_count;
}

static int fill_read(const forebay_catalog *catalog, forebay_catalog_read_answer *answer) {
    return routing_catalog_fill_read(catalog, answer) &&
           (read_answer_shape(answer) == READ_ANSWER_SHAPE || routing_fill_served_entries(catalog, answer));
}

spisor_status routing_catalog_read(void *context, const forebay_catalog_read_argument *argument,
                                   forebay_catalog_read_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, READ_SHAPE) ||
        !SPISOR_IS_EMPTY_COUNTED_ANSWER(answer, READ_ANSWER_SHAPE,
                                        answer->implementation_count | answer->provider_count | answer->slot_count |
                                            answer->entry_count | answer->entry_source_count | served_held(answer))) {
        return spisor_refuse_shape(refusal, "routing's catalog_read");
    }
    if (argument->catalog == NULL) {
        return forebay_refuse_member(refusal, "catalog", CATALOG_RULE);
    }
    if (!fill_read(argument->catalog, answer)) {
        forebay_storage_release(answer->storage);
        SPISOR_CLEAR_ANSWER(answer, read_answer_shape(answer));
        return SPISOR_OUT_OF_MEMORY;
    }
    return SPISOR_OK;
}

#define RELEASE_ANSWER(name, type, shape)                              \
    void name(void *context, type *answer) {                           \
        (void)context;                                                 \
        if (answer != NULL && spisor_has_shape(answer->size, (shape))) { \
            forebay_storage_release(answer->storage);                  \
            SPISOR_CLEAR_ANSWER(answer, shape);                        \
        }                                                              \
    }

RELEASE_ANSWER(routing_release_catalog_open_answer, forebay_catalog_open_answer, OPEN_ANSWER_SHAPE)
RELEASE_ANSWER(routing_release_catalog_event_answer, forebay_catalog_event_answer, EVENT_ANSWER_SHAPE)
RELEASE_ANSWER(routing_release_catalog_read_answer, forebay_catalog_read_answer, read_answer_shape(answer))
