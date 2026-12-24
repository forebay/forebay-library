#ifndef FOREBAY_PUBLIC_LISTING_H
#define FOREBAY_PUBLIC_LISTING_H

/**
 * @file
 * What a connector lists: a model and an account. Each is an element of an answer of forebay/connector.h, which is
 * frozen, so neither ever changes, whatever a consumer of them such as forebay/routing.h comes to need: more about one
 * arrives as a further array beside it.
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * One model a provider serves; `name` NULL when the catalog names none, and `context` and `output` its token limits
 * when `has_context` and `has_output` are 1. `takes` names what a request to it may hold when `has_takes` is 1, else it
 * is not known: `image`, `tools`, `thinking`, and `effort.` with each effort it knows, such as `effort.high`. A reader
 * passes over a name it does not know, so a new one needs no change of the contract.
 */
typedef struct forebay_catalog_model {
    const char *id;
    const char *name;
    uint32_t has_context;
    uint64_t context;
    uint32_t has_output;
    uint64_t output;
    uint32_t has_takes;
    const char *const *takes;
    size_t take_count;
} forebay_catalog_model;

/**
 * One of a provider's accounts, as its `accounts` operation lists them for a model. `id` is named in logs, so it says nothing of the
 * person; `kind` is what it is an account of, such as `acme.api-key`, NULL when the provider does not say. `available` is 1
 * when a request may be served on it now, else `available_at` is, when `knows_available_at` is 1, the epoch milliseconds its
 * limit ends; one that waits for the user, as its key is refused, names none.
 */
typedef struct forebay_provider_account {
    const char *id;
    const char *kind;
    uint32_t available;
    uint32_t knows_available_at;
    double available_at;
} forebay_provider_account;

#ifdef __cplusplus
}
#endif

#endif
