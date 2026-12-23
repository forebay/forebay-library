#ifndef ROUTING_STEP_WALK_H
#define ROUTING_STEP_WALK_H

#include "routing_support.h"

/**
 * One request's way along its chain: the model asked for, the chain, the entry last called, the last
 * failure that let the walk go on, and, once an entry was rate limited, the last limited entry's
 * headers with the latest reset any of them named (0 for none), with the provider that served the model before, NULL
 * for none and for a model the user mapped, and the log lines and the notices this step adds. The borrowed members
 * point into the call being answered.
 */
typedef struct step_walk {
    const char *requested;
    const cJSON *chain;
    int index;
    char *failure;
    const cJSON *limited_headers;
    double limited_reset_at;
    const char *served_before;
    cJSON *log;
    cJSON *notices;
} step_walk;

/** Gives the walk an empty log and empty notices; answers 0 when memory runs out, the walk still to discard. */
int routing_walk_start(step_walk *walk);

/** Appends a {level, message} line to the walk's log; answers 0 when memory runs out. */
int routing_walk_log(step_walk *walk, const char *level, const char *format, ...);

/**
 * Appends a {kind, model, text} notice to the walk's notices, `model` the one the request asked for and `text` a
 * sentence for the user; answers 0 when memory runs out.
 */
int routing_walk_notice(step_walk *walk, const char *kind, const char *format, ...);

/** Takes message as the walk's failure; answers 0 when it is NULL. */
int routing_walk_remember_failure(step_walk *walk, char *message);

/** Keeps headers as the last limited entry's, and reset_at when it is later than any reset seen; 0 names none. */
void routing_walk_remember_limit(step_walk *walk, const cJSON *headers, double reset_at);

void routing_walk_discard(step_walk *walk);

/** The model the request asked for, or `the request` for one naming none, as a sentence names it. */
const char *routing_walk_asked_for(const step_walk *walk);

const char *routing_walk_entry_member(const step_walk *walk, int index, const char *name);

/** Reads a walk routing.step answered into walk; answers 0 when memory runs out. */
int routing_walk_read(const cJSON *json, step_walk *walk);

#endif
