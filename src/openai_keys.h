#ifndef OPENAI_KEYS_H
#define OPENAI_KEYS_H

/** The extension keys the openai service puts on an IR value for what the IR has no member for. */
#define OPENAI_EXTENSION_SYSTEM_IS_STRING "$systemIsString"
#define OPENAI_EXTENSION_STOP_IS_STRING "$stopIsString"
#define OPENAI_EXTENSION_CONTENT_IS_STRING "$contentIsString"
#define OPENAI_EXTENSION_CONTENT_IS_NULL "$contentIsNull"
#define OPENAI_EXTENSION_CONTENT_IS_ABSENT "$contentIsAbsent"
#define OPENAI_EXTENSION_FUNCTION_EXTRA_RAW "$functionExtraRaw"
#define OPENAI_EXTENSION_IMAGE_URL_RAW "$imageUrlRaw"

#define OPENAI_EXTENSION_CHOICE_INDEX_RAW "$choiceIndexRaw"
#define OPENAI_EXTENSION_FINISH_REASON_RAW "$finishReasonRaw"
#define OPENAI_EXTENSION_MESSAGE_ROLE_RAW "$messageRoleRaw"
#define OPENAI_EXTENSION_CHOICE_EXTRA_RAW "$choiceExtraRaw"
#define OPENAI_EXTENSION_MESSAGE_EXTRA_RAW "$messageExtraRaw"
#define OPENAI_EXTENSION_EXTRA_CHOICES_RAW "$extraChoicesRaw"

#endif
