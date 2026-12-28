#ifndef FOREBAY_PAGES_FLOW_H
#define FOREBAY_PAGES_FLOW_H

#include "pages/state.h"

/**
 * @file
 * The action the user is in, from its question to its end: what they gave for it, what its connector asked back, and
 * what of it they still have to agree to. There is one at a time. What was given is overwritten when it goes.
 *
 * All of it is called with `mutex` held.
 */

typedef enum flow_phase {
    /** Nothing is done before its page is open. */
    FLOW_NEW,
    /** A question stands, and nothing is done before a yes. */
    FLOW_QUESTION,
    FLOW_FORM,
    /** The connector offered choices for what it asked. */
    FLOW_CHOICES,
    FLOW_RUNNING,
    FLOW_OVER
} flow_phase;

/** One input: its text, or as `value` what the user picked, which may be any JSON. */
typedef struct flow_given {
    char *name;
    char *text;
    cJSON *value;
    int is_secret;
    /** A secret that is given no more, kept so that it is still found in what the connector says. */
    int is_spent;
} flow_given;

typedef struct pages_flow {
    /** Which run is waited for; the end of an earlier one is not this flow's. */
    unsigned round;
    flow_phase phase;
    char *plugin;
    cJSON *action;
    /** The item it runs on, NULL for none. */
    cJSON *item;
    /** The entry the user picked instead of typing what it gives, NULL for none. */
    cJSON *picked;
    flow_given *given;
    size_t given_count;
    /** What the connector's last answer asked for, NULL before one. */
    cJSON *asked;
    /** For each choice it offered whether it is taken, NULL without choices or once the user types instead. */
    int *taken;
    int is_confirmed;
    /** What the run would change of what the plugin may reach, NULL for nothing, once that is known. */
    int is_reach_known;
    char *reach;
    int adds_reach;
    /** The change the user agreed to. */
    char *approved;
    char *problem;
    /** Whether the user sent the form, so that what is empty is said. */
    int is_sent;
    /** Whether memory ran out over something the user filled in, so that the form is not sent without it unseen. */
    int has_lost;
} pages_flow;

void flow_free(pages_flow *flow);

/**
 * Prepares the action `id` of a connector, on `item` or with `entry` picked for it, NULL for none; 0 when it cannot.
 * flow_open takes it on once its page is there.
 */
int flow_begin(pages_state *pages, const connector *of, const char *id, const cJSON *item, const cJSON *entry);

/** The page of a flow is seen: one that is new begins. */
void flow_open(pages_state *pages);

/** Whether the form asks for the input now. */
int flow_asks(const pages_flow *flow, const cJSON *input);

const flow_given *flow_given_for(const pages_flow *flow, const char *name);

/** Keeps the text for an input the form asks for; an empty one takes back what was given. 0 when memory runs out. */
int flow_give(pages_flow *flow, const char *name, const char *text);

/** Keeps a text or a value for the input, one of them NULL, in place of what was given; 0 when memory runs out. */
int flow_put(pages_flow *flow, const char *name, const char *text, const cJSON *value);

/** Nothing is given for the input any more. */
void flow_take_back(pages_flow *flow, const char *name);

/** The user sent the form. */
void flow_send(pages_state *pages);

/** The user said yes to the question that stands. */
void flow_agree(pages_state *pages);

/** The user took a choice, or for a list took it or gave it back. */
void flow_take(pages_state *pages, size_t choice);

/** The user goes on with the choices of a list that are taken. */
void flow_go_on_with_taken(pages_state *pages);

/** The user types what the choices are for. */
void flow_type_instead(pages_state *pages);

int flow_takes_several(const pages_flow *flow);

/** The input as an action takes it, freed with forebay_delete_overwritten; NULL when memory runs out. */
cJSON *flow_input(const pages_flow *flow);

/**
 * The text with every secret ever given for the flow left out of it, with or without the spaces around it, freed by
 * the caller; NULL when memory runs out.
 */
char *flow_without_secrets(const pages_flow *flow, const char *text);

/** What the user knows the flow's action by. */
const char *flow_called(const pages_flow *flow);

/** What the action's answer says to the user, NULL for nothing. */
const char *flow_said(const cJSON *answer);

/** What a run of the flow ended with. */
void flow_answered(pages_state *pages, const cJSON *answer);
/** `why` NULL for memory that ran out. */
void flow_failed(pages_state *pages, const char *why);
/** Takes `reach` over. */
void flow_reaches(pages_state *pages, char *reach, int adds);

#endif
