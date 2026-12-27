#ifndef FOREBAY_PAGES_OFFERS_H
#define FOREBAY_PAGES_OFFERS_H

#include "pages/state.h"

/** One model a connector offers, all of it living with the state. */
typedef struct offer {
    const connector *of;
    const char *model;
    const char *name;
    /** The name the connector offers its models under, as a model map names it. */
    const char *provider;
    /** The service that serves it, NULL when the connector names none. */
    const cJSON *item;
    /** How many tokens it takes at once, 0 when its connector does not say. */
    double context;
} offer;

/** The name the models of a connector that listed them go by. */
const char *offers_provider(const connector *of);

/** Calls `each` with every model on offer, connector by connector, until it answers 0. */
void offers_each(const pages_state *pages, int (*each)(void *context, const offer *offer), void *context);

/** The row a model is chosen by. */
const char *offers_row(sheet *sheet, const offer *offer);

#endif
