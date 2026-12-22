#ifndef OPENAI_KEYS_H
#define OPENAI_KEYS_H

/** The notes the openai service puts on an IR value, each its own, for what the IR has no member for. */
#define OPENAI_EXTENSION_SYSTEM_IS_STRING "$openai.systemIsString"
#define OPENAI_EXTENSION_STOP_IS_STRING "$openai.stopIsString"
#define OPENAI_EXTENSION_CONTENT_IS_STRING "$openai.contentIsString"
#define OPENAI_EXTENSION_CONTENT_IS_NULL "$openai.contentIsNull"
#define OPENAI_EXTENSION_CONTENT_IS_ABSENT "$openai.contentIsAbsent"
#define OPENAI_EXTENSION_FUNCTION_EXTRA_RAW "$openai.functionExtraRaw"
#define OPENAI_EXTENSION_IMAGE_URL_RAW "$openai.imageUrlRaw"
#define OPENAI_EXTENSION_CONTENT_IS_PARTS "$openai.contentIsParts"
#define OPENAI_EXTENSION_MAX_TOKENS_FIELD "$openai.maxTokensField"
#define OPENAI_EXTENSION_STREAM_IS_ABSENT "$openai.streamIsAbsent"
#define OPENAI_EXTENSION_STREAM_OPTIONS_IS_ABSENT "$openai.streamOptionsIsAbsent"
#define OPENAI_EXTENSION_SYSTEM_LAYOUT "$openai.systemLayout"
#define OPENAI_EXTENSION_ARGUMENTS_RAW "$openai.argumentsRaw"

#define OPENAI_EXTENSION_CHOICE_INDEX_RAW "$openai.choiceIndexRaw"
#define OPENAI_EXTENSION_FINISH_REASON_RAW "$openai.finishReasonRaw"
#define OPENAI_EXTENSION_MESSAGE_ROLE_RAW "$openai.messageRoleRaw"
#define OPENAI_EXTENSION_CHOICE_EXTRA_RAW "$openai.choiceExtraRaw"
#define OPENAI_EXTENSION_MESSAGE_EXTRA_RAW "$openai.messageExtraRaw"
#define OPENAI_EXTENSION_EXTRA_CHOICES_RAW "$openai.extraChoicesRaw"

/** The note holding the wire members a reading did not consume, which only this service writes back. */
#define OPENAI_EXTENSION_EXTRA "$openai.extra"

#endif
