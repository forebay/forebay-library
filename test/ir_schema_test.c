#include "support.h"

#include <math.h>

#include "spisor/json_allocation.h"
#include "vector_reader.h"

/**
 * @file
 * Every document in `test/vectors/ir/` checked against `contracts/ir.schema.json` itself: a valid one must keep the
 * schema and an invalid one must break it, so the published schema says what the IR codec and the header say. The
 * check covers the draft-07 keywords the schema uses: `$ref` into `definitions`, `type`, `enum`, `const`, `minimum`,
 * `required`, `properties`, `additionalProperties` false, `items`, `oneOf`, and `if` with `then`.
 */

#define IR_DOCUMENT_COUNT 27

static const cJSON *schema_root;

static int keeps(const cJSON *schema, const cJSON *value);

static const cJSON *resolved(const cJSON *schema) {
    const char *ref = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(schema, "$ref"));
    static const char prefix[] = "#/definitions/";
    if (ref == NULL || strncmp(ref, prefix, sizeof prefix - 1) != 0) {
        return schema;
    }
    return cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(schema_root, "definitions"),
                                            ref + sizeof prefix - 1);
}

static int is_type(const char *type, const cJSON *value) {
    if (strcmp(type, "object") == 0) {
        return cJSON_IsObject(value);
    }
    if (strcmp(type, "array") == 0) {
        return cJSON_IsArray(value);
    }
    if (strcmp(type, "string") == 0) {
        return cJSON_IsString(value);
    }
    if (strcmp(type, "boolean") == 0) {
        return cJSON_IsBool(value);
    }
    if (strcmp(type, "null") == 0) {
        return cJSON_IsNull(value);
    }
    if (strcmp(type, "number") == 0) {
        return cJSON_IsNumber(value);
    }
    return strcmp(type, "integer") == 0 && cJSON_IsNumber(value) && floor(value->valuedouble) == value->valuedouble;
}

static int keeps_type(const cJSON *type, const cJSON *value) {
    if (type == NULL) {
        return 1;
    }
    if (cJSON_IsString(type)) {
        return is_type(type->valuestring, value);
    }
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, type) {
        if (is_type(item->valuestring, value)) {
            return 1;
        }
    }
    return 0;
}

static int keeps_enum(const cJSON *allowed, const cJSON *value) {
    if (allowed == NULL) {
        return 1;
    }
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, allowed) {
        if (cJSON_Compare(item, value, 1)) {
            return 1;
        }
    }
    return 0;
}

static int keeps_object(const cJSON *schema, const cJSON *value) {
    if (!cJSON_IsObject(value)) {
        return 1;
    }
    const cJSON *properties = cJSON_GetObjectItemCaseSensitive(schema, "properties");
    const cJSON *required = cJSON_GetObjectItemCaseSensitive(schema, "required");
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, required) {
        if (cJSON_GetObjectItemCaseSensitive(value, item->valuestring) == NULL) {
            return 0;
        }
    }
    int closed = cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(schema, "additionalProperties"));
    cJSON_ArrayForEach(item, value) {
        const cJSON *property = cJSON_GetObjectItemCaseSensitive(properties, item->string);
        if (property == NULL ? closed : !keeps(property, item)) {
            return 0;
        }
    }
    return 1;
}

static int keeps_items(const cJSON *schema, const cJSON *value) {
    const cJSON *items = cJSON_GetObjectItemCaseSensitive(schema, "items");
    if (items == NULL || !cJSON_IsArray(value)) {
        return 1;
    }
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, value) {
        if (!keeps(items, item)) {
            return 0;
        }
    }
    return 1;
}

static int keeps_one_of(const cJSON *schema, const cJSON *value) {
    const cJSON *choices = cJSON_GetObjectItemCaseSensitive(schema, "oneOf");
    if (choices == NULL) {
        return 1;
    }
    int kept = 0;
    const cJSON *choice = NULL;
    cJSON_ArrayForEach(choice, choices) {
        kept += keeps(choice, value) ? 1 : 0;
    }
    return kept == 1;
}

static int keeps_condition(const cJSON *schema, const cJSON *value) {
    const cJSON *condition = cJSON_GetObjectItemCaseSensitive(schema, "if");
    const cJSON *then = cJSON_GetObjectItemCaseSensitive(schema, "then");
    return condition == NULL || then == NULL || !keeps(condition, value) || keeps(then, value);
}

static int keeps(const cJSON *schema, const cJSON *value) {
    schema = resolved(schema);
    if (schema == NULL) {
        return 0;
    }
    const cJSON *constant = cJSON_GetObjectItemCaseSensitive(schema, "const");
    const cJSON *minimum = cJSON_GetObjectItemCaseSensitive(schema, "minimum");
    return keeps_type(cJSON_GetObjectItemCaseSensitive(schema, "type"), value) &&
           keeps_enum(cJSON_GetObjectItemCaseSensitive(schema, "enum"), value) &&
           (constant == NULL || cJSON_Compare(constant, value, 1)) &&
           (minimum == NULL || !cJSON_IsNumber(value) || value->valuedouble >= minimum->valuedouble) &&
           keeps_object(schema, value) && keeps_items(schema, value) && keeps_one_of(schema, value) &&
           keeps_condition(schema, value);
}

static int check_document(const char *path) {
    cJSON *document = spisor_vector_read(path);
    const char *definition = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(document, "definition"));
    const cJSON *schema =
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(schema_root, "definitions"), definition);
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(document, "value");
    int valid = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(document, "valid"));
    if (schema == NULL || value == NULL) {
        support_fail(path, "not a document of a definition the schema has");
    } else if (keeps(schema, value) != valid) {
        support_failf(path, "the schema %s it, where the document says it is %s", valid ? "refuses" : "accepts",
                      valid ? "valid" : "invalid");
    }
    cJSON_Delete(document);
    return 1;
}

int main(void) {
    spisor_json_use_library_allocator();
    cJSON *schema = spisor_vector_read(IR_SCHEMA_PATH);
    schema_root = schema;
    if (schema == NULL) {
        support_fail("schema", IR_SCHEMA_PATH);
        return support_summary("ir_schema_test");
    }
    char *list = support_read_text(IR_VECTOR_LIST);
    int count = 0;
    for (char *line = list == NULL ? NULL : strtok(list, "\r\n"); line != NULL; line = strtok(NULL, "\r\n")) {
        count += check_document(line);
    }
    free(list);
    if (count != IR_DOCUMENT_COUNT) {
        support_failf("documents", "checked %d, not %d", count, IR_DOCUMENT_COUNT);
    }
    cJSON_Delete(schema);
    return support_summary("ir_schema_test");
}
