#include <string.h>

#include "answer_storage.h"
#include "routing_answers.h"
#include "routing_catalog_state.h"
#include "routing_limits.h"
#include "routing_model_entries.h"
#include "routing_support.h"

#define MOST_TIMERS 3
#define RESERVED_SLOTS 5

/** Longer than a provider that starts slowly takes, and short of what a user waits before a word. */
#define SILENT_AFTER_MILLISECONDS 10000

const catalog_round *routing_catalog_acted_round(const forebay_catalog *catalog, const catalog_prepared *prepared) {
    return prepared->round != NULL ? prepared->round : catalog->round;
}

/** The first round whose requests wait on the acted round once the plan superseded what it supersedes, 0 for none. */
static uint64_t first_waiting(const forebay_catalog *catalog, const catalog_plan *plan) {
    if (catalog->first_waiting != 0 || !plan->supersedes) {
        return catalog->first_waiting;
    }
    return catalog->round->id;
}

static void add_timer(forebay_catalog_timer *timers, size_t *count, uint32_t change, uint32_t kind, uint64_t round,
                      double due) {
    forebay_catalog_timer *timer = &timers[(*count)++];
    timer->change = change;
    timer->kind = kind;
    timer->round = round;
    timer->due = due;
}

static int fill_timers(const forebay_catalog *catalog, const catalog_plan *plan, const catalog_round *acted,
                       double now, forebay_catalog_event_answer *answer) {
    forebay_limits_answer limits = SPISOR_INIT(forebay_limits_answer);
    forebay_catalog_timer timers[MOST_TIMERS];
    size_t count = 0;
    routing_read_limits(&limits);
    if (plan->supersedes) {
        add_timer(timers, &count, FOREBAY_CATALOG_CLEAR, FOREBAY_CATALOG_ROUND_CLOSE, catalog->round->id, 0);
    }
    if (plan->clears_close_timer) {
        add_timer(timers, &count, FOREBAY_CATALOG_CLEAR, FOREBAY_CATALOG_ROUND_CLOSE, acted->id, 0);
    }
    if (plan->starts && !plan->closes) {
        add_timer(timers, &count, FOREBAY_CATALOG_SET, FOREBAY_CATALOG_ROUND_CLOSE, acted->id,
                  now + (double)limits.models_budget_milliseconds);
    }
    if (plan->sets_period) {
        add_timer(timers, &count, FOREBAY_CATALOG_SET, FOREBAY_CATALOG_PERIOD, 0,
                  now + (double)limits.refresh_every_milliseconds);
    }
    forebay_catalog_timer *filled = forebay_storage_array(&answer->storage, count, sizeof *filled);
    if (count > 0 && filled == NULL) {
        return 0;
    }
    if (count > 0) {
        memcpy(filled, timers, count * sizeof *filled);
    }
    answer->timers = filled;
    answer->timer_count = count;
    return 1;
}

/** The implementations the acted round asks itself, which those that still owe an earlier one an answer are not. */
static int fill_asks(const catalog_round *acted, forebay_catalog_event_answer *answer) {
    forebay_limits_answer limits = SPISOR_INIT(forebay_limits_answer);
    const char **asks = forebay_storage_array(&answer->storage, acted->count, sizeof *asks);
    if (acted->count > 0 && asks == NULL) {
        return 0;
    }
    for (size_t index = 0; index < acted->count; index++) {
        if (acted->asks[index].round != acted->id) {
            continue;
        }
        if (!forebay_storage_text(&answer->storage, acted->implementations[index], &asks[answer->ask_count++])) {
            return 0;
        }
    }
    routing_read_limits(&limits);
    answer->ask_round = acted->id;
    answer->asks = asks;
    answer->budget_milliseconds = limits.models_budget_milliseconds;
    return 1;
}

static int fill_released(uint64_t first, uint64_t last, forebay_catalog_event_answer *answer) {
    size_t count = (size_t)(last - first + 1);
    uint64_t *released = forebay_storage_array(&answer->storage, count, sizeof *released);
    if (released == NULL) {
        return 0;
    }
    for (size_t index = 0; index < count; index++) {
        released[index] = first + index;
    }
    answer->released = released;
    answer->released_count = count;
    return 1;
}

int routing_catalog_fill_answer(const forebay_catalog *catalog, const catalog_plan *plan,
                                const forebay_catalog_event_argument *event, const catalog_prepared *prepared,
                                const cJSON *log, forebay_catalog_event_answer *answer) {
    const catalog_round *acted = routing_catalog_acted_round(catalog, prepared);
    uint64_t waiting = first_waiting(catalog, plan);
    answer->wait_round = plan->waits ? acted->id : 0;
    return (!plan->starts || fill_asks(acted, answer)) && fill_timers(catalog, plan, acted, event->now, answer) &&
           (!plan->closes || fill_released(waiting != 0 ? waiting : acted->id, acted->id, answer)) &&
           routing_read_log(&answer->storage, log, &answer->log, &answer->log_count);
}

static int is_offered(const catalog_round *round, const char *implementation) {
    for (size_t index = 0; index < round->count; index++) {
        if (strcmp(round->implementations[index], implementation) == 0) {
            return 1;
        }
    }
    return 0;
}

/** Frees the gone answers of the provider `name`, which answered again or left again. */
static void forget_gone(forebay_catalog *catalog, const char *name) {
    catalog_kept **link = &catalog->gone;
    while (*link != NULL) {
        catalog_kept *gone = *link;
        if (strcmp(gone->provider.provider, name) == 0) {
            *link = gone->next;
            routing_catalog_free_kept(gone);
        } else {
            link = &gone->next;
        }
    }
}

/** Moves every kept answer of an implementation `round` does not offer to the gone ones. */
static void drop_unoffered(forebay_catalog *catalog, const catalog_round *round) {
    catalog_kept **link = &catalog->kept;
    while (*link != NULL) {
        catalog_kept *kept = *link;
        if (is_offered(round, kept->implementation)) {
            link = &kept->next;
        } else {
            *link = kept->next;
            forget_gone(catalog, kept->provider.provider);
            kept->next = catalog->gone;
            catalog->gone = kept;
        }
    }
}

static void keep(forebay_catalog *catalog, catalog_kept *fresh) {
    catalog_kept **link = &catalog->kept;
    while (*link != NULL && strcmp((*link)->implementation, fresh->implementation) != 0) {
        link = &(*link)->next;
    }
    if (*link != NULL) {
        catalog_kept *replaced = *link;
        *link = replaced->next;
        routing_catalog_free_kept(replaced);
    }
    forget_gone(catalog, fresh->provider.provider);
    fresh->next = catalog->kept;
    catalog->kept = fresh;
}

/** Whether the closing `round` asked an implementation the next one lacks that never answered, so left no name. */
static int leaves_nameless(const forebay_catalog *catalog, const catalog_round *next) {
    const catalog_round *round = catalog->round;
    for (size_t index = 0; round != NULL && index < round->count; index++) {
        const char *implementation = round->implementations[index];
        if (!is_offered(next, implementation) && routing_catalog_kept_of(catalog, NULL, implementation) == NULL) {
            return 1;
        }
    }
    return 0;
}

static void start_prepared_round(forebay_catalog *catalog, const catalog_plan *plan, catalog_prepared *prepared) {
    catalog->first_waiting = first_waiting(catalog, plan);
    catalog->has_nameless_gone |= leaves_nameless(catalog, prepared->round);
    routing_catalog_free_round(catalog->round);
    catalog->round = prepared->round;
    prepared->round = NULL;
    drop_unoffered(catalog, catalog->round);
}

/** Moves a prepared tree over the one held, when there is one. */
static void take_tree(cJSON **held, cJSON **prepared) {
    if (*prepared != NULL) {
        cJSON_Delete(*held);
        *held = *prepared;
        *prepared = NULL;
    }
}

static void settle(catalog_ask *ask, const catalog_plan *plan) {
    ask->is_settled = 1;
    ask->is_out = ask->is_out && plan->answered_round != ask->round;
    ask->answered = plan->stores ? plan->answered_round : ask->answered;
}

void routing_catalog_commit(forebay_catalog *catalog, const catalog_plan *plan, catalog_prepared *prepared) {
    catalog->now = plan->now;
    if (plan->starts) {
        start_prepared_round(catalog, plan, prepared);
    }
    if (plan->answers) {
        settle(&catalog->round->asks[plan->answered], plan);
    }
    if (plan->stores) {
        keep(catalog, prepared->kept);
        prepared->kept = NULL;
    }
    take_tree(&catalog->unreadable, &prepared->unreadable);
    if (prepared->map != NULL) {
        cJSON_Delete(catalog->unreadable);
        catalog->unreadable = NULL;
    }
    take_tree(&catalog->map, &prepared->map);
    if (plan->takes_settings) {
        cJSON_Delete(catalog->declined);
        catalog->declined = NULL;
        take_tree(&catalog->settings, &prepared->settings);
        take_tree(&catalog->declined, &prepared->declined);
    }
    take_tree(&catalog->contested, &prepared->contested);
    if (prepared->has_doubt_news) {
        cJSON_Delete(catalog->doubt);
        catalog->doubt = prepared->doubt;
        prepared->doubt = NULL;
    }
    catalog->is_ahead |= plan->takes_settings;
    if (plan->closes) {
        catalog->is_ahead = 0;
        catalog->round->closed = 1;
        catalog->first_waiting = 0;
    }
}

static int fill_read_providers(const forebay_catalog *catalog, forebay_catalog_read_answer *answer) {
    const catalog_round *round = catalog->round;
    size_t total = round == NULL ? 0 : round->count;
    const char **implementations = forebay_storage_array(&answer->storage, total, sizeof *implementations);
    forebay_catalog_provider *providers = forebay_storage_array(&answer->storage, total, sizeof *providers);
    size_t count = 0;
    if (total > 0 && (implementations == NULL || providers == NULL)) {
        return 0;
    }
    for (size_t index = 0; index < total; index++) {
        const catalog_kept *kept = routing_catalog_kept_of(catalog, NULL, round->implementations[index]);
        if (kept == NULL) {
            continue;
        }
        if (!forebay_storage_text(&answer->storage, kept->implementation, &implementations[count]) ||
            !routing_catalog_copy_provider(&answer->storage, &kept->provider, &providers[count])) {
            return 0;
        }
        count++;
    }
    answer->implementations = implementations;
    answer->implementation_count = count;
    answer->providers = providers;
    answer->provider_count = count;
    return 1;
}

/** How many entries a gone provider has in its slot: one a model, and one without a model for a provider of none. */
static size_t gone_entries_of(const catalog_kept *gone) {
    return gone->provider.model_count == 0 ? 1 : gone->provider.model_count;
}

static size_t count_gone_entries(const forebay_catalog *catalog) {
    size_t count = 0;
    for (const catalog_kept *gone = catalog->gone; gone != NULL; gone = gone->next) {
        count += gone_entries_of(gone);
    }
    return count;
}

static int fill_gone_slot(const forebay_catalog *catalog, void **storage, forebay_slot *slot) {
    size_t total = count_gone_entries(catalog);
    forebay_assignment *chain = forebay_storage_array(storage, total, sizeof *chain);
    if (total > 0 && chain == NULL) {
        return 0;
    }
    for (const catalog_kept *gone = catalog->gone; gone != NULL; gone = gone->next) {
        for (size_t index = 0; index < gone_entries_of(gone); index++) {
            const char *model = gone->provider.model_count == 0 ? "" : gone->provider.models[index].id;
            forebay_assignment *assignment = &chain[slot->count++];
            if (!forebay_storage_text(storage, gone->provider.provider, &assignment->provider) ||
                !forebay_storage_text(storage, model, &assignment->model)) {
                return 0;
            }
        }
    }
    slot->chain = chain;
    return forebay_storage_text(storage, ROUTING_GONE_SLOT, &slot->slot);
}

/** Fills the slot `name` with one assignment whose model is `says`. */
static int fill_saying_slot(void **storage, const char *name, const char *says, forebay_slot *slot) {
    forebay_assignment *said = forebay_storage_array(storage, 1, sizeof *said);
    if (said == NULL || !forebay_storage_text(storage, "", &said->provider) ||
        !forebay_storage_text(storage, says, &said->model)) {
        return 0;
    }
    slot->chain = said;
    slot->count = 1;
    return forebay_storage_text(storage, name, &slot->slot);
}

static int fill_unanswered_slot(void **storage, const char *state, forebay_slot *slot) {
    return state[0] == '\0' ? forebay_storage_text(storage, ROUTING_UNANSWERED_SLOT, &slot->slot)
                            : fill_saying_slot(storage, ROUTING_UNANSWERED_SLOT, state, slot);
}

/**
 * What is to be told of the implementations offered that have no answer kept: NULL when there is none, ROUTING_SILENT
 * when each is past its wait, ROUTING_ASKING while an open round waits for one, ROUTING_LATE while one may still answer the
 * round that closed without it, else an empty text, as of those that failed and of a catalog no one asked yet, which knows of
 * none either way.
 */
static const char *unanswered_state(const forebay_catalog *catalog) {
    const catalog_round *round = catalog->round;
    size_t unanswered = 0;
    size_t silent = 0;
    int is_one_awaited = 0;
    for (size_t index = 0; round != NULL && index < round->count; index++) {
        if (routing_catalog_kept_of(catalog, NULL, round->implementations[index]) == NULL) {
            int is_past_its_wait = catalog->now - round->asks[index].since >= SILENT_AFTER_MILLISECONDS;
            unanswered++;
            silent += is_past_its_wait;
            is_one_awaited |= !is_past_its_wait && round->asks[index].is_out;
        }
    }
    if (round == NULL || unanswered == 0) {
        return round == NULL ? "" : NULL;
    }
    if (silent == unanswered) {
        return ROUTING_SILENT;
    }
    if (!is_one_awaited) {
        return "";
    }
    return round->closed ? ROUTING_LATE : ROUTING_ASKING;
}

/** Whether an entry of the stored map names a model its provider, which has answered, has not listed. */
static int is_unlisted(const forebay_catalog *catalog, const cJSON *entry) {
    const char *provider = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(entry, "provider"));
    const char *model = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(entry, "model"));
    int is_known = 0;
    for (const catalog_kept *kept = catalog->kept; provider != NULL && model != NULL && kept != NULL; kept = kept->next) {
        if (strcmp(kept->provider.provider, provider) != 0) {
            continue;
        }
        is_known = 1;
        for (size_t index = 0; index < kept->provider.model_count; index++) {
            if (strcmp(kept->provider.models[index].id, model) == 0) {
                return 0;
            }
        }
    }
    return is_known;
}

/** Whether the map the user just changed names a model that the round it started may still bring. */
static int is_map_ahead(const forebay_catalog *catalog) {
    const cJSON *map = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(catalog->settings, "routing"), "modelMap");
    const cJSON *chain = NULL;
    const cJSON *entry = NULL;
    if (!catalog->is_ahead) {
        return 0;
    }
    cJSON_ArrayForEach(chain, map) {
        cJSON_ArrayForEach(entry, chain) {
            if (is_unlisted(catalog, entry)) {
                return 1;
            }
        }
    }
    return 0;
}

static int is_nothing(const cJSON *setting) {
    return setting == NULL || cJSON_IsNull(setting);
}

/** Whether the settings held choose no model for any slot; ones of another shape are no such choice. */
static int is_nothing_chosen(const cJSON *settings) {
    const cJSON *routing = cJSON_GetObjectItemCaseSensitive(settings, "routing");
    const cJSON *map = cJSON_GetObjectItemCaseSensitive(routing, "modelMap");
    const cJSON *chain = NULL;
    if (is_nothing(routing) || (cJSON_IsObject(routing) && is_nothing(map))) {
        return 1;
    }
    cJSON_ArrayForEach(chain, map) {
        if (!cJSON_IsArray(chain) || chain->child != NULL) {
            return 0;
        }
    }
    return cJSON_IsObject(map);
}

static const char NO_RECORD[] = "the setting routing is no record of settings, so repair it";

/** Fills the slot that says the user chose no model, or why that cannot be told; none once one is chosen. */
static int fill_unchosen_slot(const forebay_catalog *catalog, void **storage, forebay_slot *slots, size_t *count) {
    const cJSON *routing = cJSON_GetObjectItemCaseSensitive(catalog->settings, "routing");
    int is_misshapen = !is_nothing(routing) && !cJSON_IsObject(routing);
    const char *doubt = is_misshapen ? NO_RECORD : cJSON_GetStringValue(catalog->doubt);
    if (catalog->unreadable != NULL || (!is_misshapen && !is_nothing_chosen(catalog->settings))) {
        return 1;
    }
    return doubt == NULL ? forebay_storage_text(storage, ROUTING_UNCHOSEN_SLOT, &slots[(*count)++].slot)
                         : fill_saying_slot(storage, ROUTING_UNCHOSEN_SLOT, doubt, &slots[(*count)++]);
}

/** Fills the slots routing keeps for itself that the catalog's state calls for; 0 when memory runs out. */
static int fill_reserved_slots(const forebay_catalog *catalog, void **storage, forebay_slot *slots, size_t *count) {
    const char *state = unanswered_state(catalog);
    if ((catalog->gone != NULL || catalog->has_nameless_gone) &&
        !fill_gone_slot(catalog, storage, &slots[(*count)++])) {
        return 0;
    }
    if (state != NULL && !fill_unanswered_slot(storage, state, &slots[(*count)++])) {
        return 0;
    }
    if (is_map_ahead(catalog) && !forebay_storage_text(storage, ROUTING_AHEAD_SLOT, &slots[(*count)++].slot)) {
        return 0;
    }
    if (!fill_unchosen_slot(catalog, storage, slots, count)) {
        return 0;
    }
    return catalog->unreadable == NULL || fill_saying_slot(storage, ROUTING_UNREADABLE_SLOT,
                                                           catalog->unreadable->valuestring, &slots[(*count)++]);
}

/** The model map's slots, then those routing keeps for itself. */
static int fill_slots(const forebay_catalog *catalog, forebay_catalog_read_answer *answer) {
    const forebay_slot *mapped = NULL;
    size_t count = 0;
    if (!routing_read_slots(&answer->storage, catalog->map, &mapped, &count)) {
        return 0;
    }
    forebay_slot *slots = forebay_storage_array(&answer->storage, count + RESERVED_SLOTS, sizeof *slots);
    if (slots == NULL) {
        return 0;
    }
    if (count > 0) {
        memcpy(slots, mapped, count * sizeof *slots);
    }
    if (!fill_reserved_slots(catalog, &answer->storage, slots, &count)) {
        return 0;
    }
    answer->slots = slots;
    answer->slot_count = count;
    return 1;
}

/** The names of the providers that left, `*count` of them; NULL when memory runs out. */
static const char **gone_names(const forebay_catalog *catalog, void **storage, size_t *count) {
    const catalog_kept *gone = NULL;
    size_t total = 0;
    for (gone = catalog->gone; gone != NULL; gone = gone->next) {
        total++;
    }
    const char **names = forebay_storage_array(storage, total + 1, sizeof *names);
    for (gone = catalog->gone; names != NULL && gone != NULL; gone = gone->next) {
        names[(*count)++] = gone->provider.provider;
    }
    return names;
}

static int fill_entries(const forebay_catalog *catalog, forebay_catalog_read_answer *answer) {
    routing_entry_list list = {NULL, NULL, 0};
    size_t gone_count = 0;
    const char **gone = gone_names(catalog, &answer->storage, &gone_count);
    int is_filled = gone != NULL && routing_fill_model_entries(&answer->storage, &catalog->defaults, answer->providers,
                                                               answer->provider_count, gone, gone_count, &list);
    answer->entries = list.entries;
    answer->entry_count = list.count;
    answer->entry_sources = list.sources;
    answer->entry_source_count = list.count;
    return is_filled;
}

int routing_catalog_fill_read(const forebay_catalog *catalog, forebay_catalog_read_answer *answer) {
    return fill_read_providers(catalog, answer) && fill_slots(catalog, answer) && fill_entries(catalog, answer);
}
