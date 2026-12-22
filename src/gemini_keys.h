#ifndef GEMINI_KEYS_H
#define GEMINI_KEYS_H

/** The notes the gemini service puts on an IR value, each its own, for what the IR has no member for. */
#define GEMINI_EXTENSION_ROLE_IS_ABSENT "$gemini.roleIsAbsent"
#define GEMINI_EXTENSION_ROLE_RAW "$gemini.roleRaw"
#define GEMINI_EXTENSION_PARTS_IS_ABSENT "$gemini.partsIsAbsent"
#define GEMINI_EXTENSION_SYSTEM_INSTRUCTION_EXTRA "$gemini.systemInstructionExtra"
#define GEMINI_EXTENSION_TOOLS_EXTRA "$gemini.toolsExtra"
#define GEMINI_EXTENSION_TOOLS_LAYOUT "$gemini.toolsLayout"
#define GEMINI_EXTENSION_PARAMETERS_IS_SCHEMA "$gemini.parametersIsSchema"
#define GEMINI_EXTENSION_ALLOWED_FUNCTION_NAMES "$gemini.allowedFunctionNames"
#define GEMINI_EXTENSION_TOOL_CONFIG_EXTRA "$gemini.toolConfigExtra"
#define GEMINI_EXTENSION_MODE_RAW "$gemini.modeRaw"
#define GEMINI_EXTENSION_MODE_IS_ABSENT "$gemini.modeIsAbsent"
#define GEMINI_EXTENSION_CALLING_CONFIG_EXTRA "$gemini.functionCallingConfigExtra"
#define GEMINI_EXTENSION_INCLUDE_THOUGHTS "$gemini.includeThoughts"
#define GEMINI_EXTENSION_INCLUDE_THOUGHTS_IS_ABSENT "$gemini.includeThoughtsIsAbsent"
#define GEMINI_EXTENSION_THINKING_CONFIG_EXTRA "$gemini.thinkingConfigExtra"
#define GEMINI_EXTENSION_GENERATION_CONFIG_EXTRA "$gemini.generationConfigExtra"
#define GEMINI_EXTENSION_EMPTY_GENERATION_CONFIG "$gemini.emptyGenerationConfig"
#define GEMINI_EXTENSION_SNAKE_CASE "$gemini.snakeCase"

#define GEMINI_EXTENSION_ID_FROM_NAME "$gemini.idFromName"
#define GEMINI_EXTENSION_NAME_RAW "$gemini.nameRaw"
#define GEMINI_EXTENSION_NAME_IS_ABSENT "$gemini.nameIsAbsent"
#define GEMINI_EXTENSION_RESPONSE_RAW "$gemini.responseRaw"
#define GEMINI_EXTENSION_RESPONSE_IS_ABSENT "$gemini.responseIsAbsent"
#define GEMINI_EXTENSION_ARGS_IS_ABSENT "$gemini.argsIsAbsent"
#define GEMINI_EXTENSION_ARGS_IS_NULL "$gemini.argsIsNull"
#define GEMINI_EXTENSION_TEXT_IS_ABSENT "$gemini.textIsAbsent"
#define GEMINI_EXTENSION_MIME_TYPE_IS_ABSENT "$gemini.mimeTypeIsAbsent"
#define GEMINI_EXTENSION_PART_EXTRA_RAW "$gemini.partExtraRaw"
#define GEMINI_EXTENSION_INNER_EXTRA_RAW "$gemini.innerExtraRaw"

#define GEMINI_EXTENSION_RESPONSE_ID_IS_ABSENT "$gemini.responseIdIsAbsent"
#define GEMINI_EXTENSION_MODEL_VERSION_IS_ABSENT "$gemini.modelVersionIsAbsent"
#define GEMINI_EXTENSION_CANDIDATES_IS_ABSENT "$gemini.candidatesIsAbsent"
#define GEMINI_EXTENSION_CANDIDATES_EXTRA "$gemini.candidatesExtra"
#define GEMINI_EXTENSION_CANDIDATE_EXTRA "$gemini.candidateExtra"
#define GEMINI_EXTENSION_CANDIDATE_INDEX_RAW "$gemini.candidateIndexRaw"
#define GEMINI_EXTENSION_CANDIDATE_INDEX_IS_ABSENT "$gemini.candidateIndexIsAbsent"
#define GEMINI_EXTENSION_FINISH_REASON_RAW "$gemini.finishReasonRaw"
#define GEMINI_EXTENSION_FINISH_REASON_IS_ABSENT "$gemini.finishReasonIsAbsent"
#define GEMINI_EXTENSION_CONTENT_IS_ABSENT "$gemini.contentIsAbsent"
#define GEMINI_EXTENSION_CONTENT_EXTRA "$gemini.contentExtra"

/** The note holding the wire members a reading did not consume, which only this service writes back. */
#define GEMINI_EXTENSION_EXTRA "$gemini.extra"

#endif
