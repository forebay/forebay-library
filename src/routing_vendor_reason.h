#ifndef ROUTING_VENDOR_REASON_H
#define ROUTING_VENDOR_REASON_H

/**
 * What a failure's body says went wrong, its `error` or `message` as every vendor's format has them, on one line and cut to what
 * a terminal shows; freed by the caller. NULL when it says nothing, is no JSON or memory runs out, as a reply does without it.
 */
char *routing_vendor_reason(const char *body);

#endif
