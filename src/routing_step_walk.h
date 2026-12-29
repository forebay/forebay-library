#ifndef ROUTING_STEP_WALK_H
#define ROUTING_STEP_WALK_H

#include "routing_support.h"

/**
 * One request's way along its chain: the model asked for, the chain, the entry last called, the last
 * failure that let the walk go on, and, once an entry was rate limited, the reset of the one
 * that answers again first (0 for none named) with its headers, `last_server` who served the model asked for
 * last as the host's record says ({provider, plugin?}), NULL for nobody known, `is_record_unread`
 * whether that record's file could not be read by then, `served_before` the same once it counts, so NULL for a
 * model the user mapped too, `is_plain` whether a model no slot holds was picked by its own id, `is_server_kept`
 * whether who answers is kept there, and the log lines and the notices this step adds. `own` is what the host tells
 * of the application's own service (routing_own_service.h), NULL for nothing, `models` what each provider offers now, `is_own_model` whether the model asked for
 * is one that service answers, `is_count` whether only the tokens are asked for, `rest_until`, unless 0, until when
 * this step learned that service is limited, `is_login_refused` whether it learned that the service refuses the login, and
 * `is_standing_in` whether an entry before the one called has no running provider or is not offered any more, and `is_refreshed` whether the host asked
 * for the models anew for this request, and `interface_command` what opens the interface. `asked` are the targets asked so
 * far, each at most once for a request, `gone` the report of the one that no longer offered its model, NULL for none,
 * `is_slot_name` whether the model asked for is the name of a slot or a tier, as a window is handed it in place of the application's
 * own, and `lacks_login` whether the own login was passed over because the window was opened without it. `has_failed` is whether one that was asked
 * failed, and `unasked` why the host did not ask the entry this step reads of, NULL for one it asked. Of the entry last called,
 * `picked_account` is the account its provider chose and failed on, NULL for none, `accounts` those it listed since, NULL before
 * it was asked, `account_index` the one of them that was called, -1 for none, `failed` the report that stands when no other
 * account is left, set only while the accounts are asked for, and `entry_limited_headers` and `entry_limited_reset_at` the limit of
 * its account that answers again first, as the walk keeps that of its entries, which it is only once the entry counts as limited. `has_waited` is whether a short limit was
 * waited out for this request, `is_waiting` whether this step asks for that, `is_taken_out` whether the user took the entry out of the map while it was asked, `is_picked` whether they picked the model by its id in the application, and `pick_model` with what they pick another one there, NULL for its own list,
 * `takes_model_id` whether they may name one there that its list does not hold. The borrowed members point into the call being answered.
 */
typedef struct step_walk {
    const char *requested;
    const cJSON *chain;
    int index;
    char *failure;
    const cJSON *limited_headers;
    double limited_reset_at;
    const cJSON *last_server;
    int is_record_unread;
    const cJSON *served_before;
    int is_plain;
    int is_server_kept;
    const cJSON *own;
    const cJSON *models;
    int is_own_model;
    int is_count;
    double rest_until;
    int is_login_refused;
    int is_standing_in;
    int is_refreshed;
    const char *interface_command;
    cJSON *asked;
    const cJSON *gone;
    int is_slot_name;
    int lacks_login;
    int has_failed;
    const char *unasked;
    const char *picked_account;
    const cJSON *accounts;
    int account_index;
    const cJSON *failed;
    const cJSON *entry_limited_headers;
    double entry_limited_reset_at;
    int has_waited;
    int is_waiting;
    int is_taken_out;
    int is_choice_gone;
    int is_picked;
    const char *pick_model;
    int takes_model_id;
    cJSON *log;
    cJSON *notices;
} step_walk;

/** Gives the walk an empty log and empty notices; answers 0 when memory runs out, the walk still to discard. */
int routing_walk_start(step_walk *walk);

/** Whether the model asked for is the entry's, by its own id or its full one. */
int routing_walk_is_asked_for(const step_walk *walk, int index);

/** Appends a {level, message} line to the walk's log; answers 0 when memory runs out. */
int routing_walk_log(step_walk *walk, const char *level, const char *format, ...);

/**
 * Appends a {kind, model, text} notice to the walk's notices, `model` the one the request asked for and `text` a
 * sentence for the user; answers 0 when memory runs out.
 */
int routing_walk_notice(step_walk *walk, const char *kind, const char *format, ...);

/** Takes message as the walk's failure; answers 0 when it is NULL. */
int routing_walk_remember_failure(step_walk *walk, char *message);

/** Remembers why an entry was not asked, after what one that was asked failed with, when one did; 0 when memory runs out. */
int routing_walk_remember_unasked(step_walk *walk, const char *reason);

/** Keeps reset_at and the headers it came with unless another limited entry answers again before; 0 names none. */
void routing_walk_remember_limit(step_walk *walk, const cJSON *headers, double reset_at);

/** The same for the accounts of the entry last called. */
void routing_walk_remember_entry_limit(step_walk *walk, const cJSON *headers, double reset_at);

void routing_walk_discard(step_walk *walk);

/** The model the request asked for, or `the request` for one naming none, as a sentence names it. */
const char *routing_walk_asked_for(const step_walk *walk);

/** Whether the entry is the application's own login. */
int routing_walk_is_own(const step_walk *walk, int index);

/** The entry's provider and its model as a sentence names them: the own login, and the model asked for, which it answers. */
const char *routing_walk_provider(const step_walk *walk, int index);
const char *routing_walk_model(const step_walk *walk, int index);

/** Whether the entry's provider is one of `providers`, those that run, and offers its model; never the own login. */
int routing_walk_is_offered(const step_walk *walk, const cJSON *providers, int index);

/** Whether the entry's provider runs but does not offer its model; never the own login. */
int routing_walk_is_unlisted(const step_walk *walk, const cJSON *providers, int index);

/** The entry as a sentence names it, `alpha's alpha-large` or the own login; NULL when memory runs out. */
char *routing_walk_target(const step_walk *walk, int index);

/** Whether two entries of chains are one target: the own login, or one model of one provider. */
int routing_walk_is_same_target(const cJSON *entry, const cJSON *other);

/** Whether the entry was asked for this request already. */
int routing_walk_was_asked(const step_walk *walk, int index);

/** Notes the entry as asked; answers 0 when memory runs out. */
int routing_walk_note_asked(step_walk *walk, int index);

/** Reads a walk routing.step answered into walk; answers 0 when memory runs out. */
int routing_walk_read(const cJSON *json, step_walk *walk);

#endif
