#ifndef ANTHROPIC_KEYS_H
#define ANTHROPIC_KEYS_H

/** The notes the anthropic service puts on an IR value, each its own, for what the IR has no member for. */
#define ANTHROPIC_EXTENSION_CONTENT_IS_STRING "$anthropic.contentIsString"
#define ANTHROPIC_EXTENSION_SYSTEM_IS_STRING "$anthropic.systemIsString"
#define ANTHROPIC_EXTENSION_THINKING_TYPE "$anthropic.thinkingType"
#define ANTHROPIC_EXTENSION_THINKING_EXTRA "$anthropic.thinkingExtra"
#define ANTHROPIC_EXTENSION_OUTPUT_CONFIG_EXTRA "$anthropic.outputConfigExtra"
#define ANTHROPIC_EXTENSION_MAX_TOKENS_IS_ABSENT "$anthropic.maxTokensIsAbsent"
#define ANTHROPIC_EXTENSION_CACHE_CONTROL_EXTRA "$anthropic.cacheControlExtra"
#define ANTHROPIC_EXTENSION_IMAGE_SOURCE_RAW "$anthropic.imageSourceRaw"
#define ANTHROPIC_EXTENSION_REDACTED "$anthropic.redacted"
#define ANTHROPIC_EXTENSION_REDACTED_DATA "$anthropic.redactedThinkingData"

#define ANTHROPIC_EXTENSION_STOP_REASON_RAW "$anthropic.stopReasonRaw"
#define ANTHROPIC_EXTENSION_STOP_SEQUENCE_RAW "$anthropic.stopSequenceRaw"
#define ANTHROPIC_EXTENSION_TYPE_RAW "$anthropic.typeRaw"
#define ANTHROPIC_EXTENSION_ROLE_RAW "$anthropic.roleRaw"

/** The note holding the wire members a reading did not consume, which only this service writes back. */
#define ANTHROPIC_EXTENSION_EXTRA "$anthropic.extra"

#endif
