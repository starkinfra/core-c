/* api.py: resource names to endpoints and envelope keys, and the outbound cast. */

#include <stdlib.h>
#include <string.h>
#include "../internal.h"

/* str.replace: every non-overlapping occurrence, left to right */
static int replaceAll(const char *text, const char *needle, const char *replacement, char **out)
{
    size_t length = 0;
    size_t capacity = 0;
    char *buffer = NULL;
    size_t needleLength = strlen(needle);
    const char *cursor = text;

    while (*cursor != '\0') {
        if (strncmp(cursor, needle, needleLength) == 0) {
            if (starkcoreAppendString(&buffer, &length, &capacity, replacement) != STARKCORE_OK) {
                free(buffer);
                return STARKCORE_ERROR_MEMORY;
            }
            cursor += needleLength;
            continue;
        }
        if (starkcoreAppend(&buffer, &length, &capacity, cursor, 1) != STARKCORE_OK) {
            free(buffer);
            return STARKCORE_ERROR_MEMORY;
        }
        cursor++;
    }
    if (buffer == NULL) {
        buffer = starkcoreStrdup("");
        if (buffer == NULL) {
            return STARKCORE_ERROR_MEMORY;
        }
    }
    *out = buffer;
    return STARKCORE_OK;
}

int starkcore_api_endpoint(const char *resource_name, char **out)
{
    char *kebab = NULL;
    char *logged = NULL;
    int status;

    if (resource_name == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    status = starkcore_case_camel_to_kebab(resource_name, &kebab);
    if (status != STARKCORE_OK) {
        return status;
    }
    status = replaceAll(kebab, "-log", "/log", &logged);
    free(kebab);
    if (status != STARKCORE_OK) {
        return status;
    }
    status = replaceAll(logged, "-attempt", "/attempt", out);
    free(logged);
    return status;
}

int starkcore_api_last_name(const char *resource_name, char **out)
{
    char *kebab = NULL;
    const char *last;
    int status;

    if (resource_name == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    status = starkcore_case_camel_to_kebab(resource_name, &kebab);
    if (status != STARKCORE_OK) {
        return status;
    }
    last = strrchr(kebab, '-');
    last = last == NULL ? kebab : last + 1;
    *out = starkcoreStrdup(last);
    free(kebab);
    return *out == NULL ? STARKCORE_ERROR_MEMORY : STARKCORE_OK;
}

int starkcore_api_last_name_plural(const char *resource_name, char **out)
{
    char *base = NULL;
    size_t length;
    char *buffer = NULL;
    size_t bufferLength = 0;
    size_t capacity = 0;
    int status = starkcore_api_last_name(resource_name, &base);

    if (status != STARKCORE_OK) {
        return status;
    }
    length = strlen(base);
    if (length > 0 && base[length - 1] == 's') {
        *out = base;
        return STARKCORE_OK;
    }
    /* "y" but not "ey" -> "ies"; python applies this to "boy" as well */
    if (length > 0 && base[length - 1] == 'y' && !(length > 1 && base[length - 2] == 'e')) {
        status = starkcoreAppend(&buffer, &bufferLength, &capacity, base, length - 1);
        if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &bufferLength, &capacity, "ies"); }
    } else {
        status = starkcoreAppendString(&buffer, &bufferLength, &capacity, base);
        if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &bufferLength, &capacity, "s"); }
    }
    free(base);
    if (status != STARKCORE_OK) {
        free(buffer);
        return status;
    }
    *out = buffer;
    return STARKCORE_OK;
}

/* cast_json_to_api_format, recursively through cast_values: objects get camelCased
   keys and lose null-valued members; arrays are mapped and keep their nulls. */
static cJSON *castNode(const cJSON *node, int depth)
{
    if (node == NULL || depth > 64) {
        return NULL;
    }
    if (cJSON_IsObject(node)) {
        cJSON *object = cJSON_CreateObject();
        const cJSON *member;
        if (object == NULL) {
            return NULL;
        }
        cJSON_ArrayForEach(member, node) {
            char *camel = NULL;
            cJSON *value;
            if (cJSON_IsNull(member)) {
                continue;
            }
            if (starkcore_case_snake_to_camel(member->string, &camel) != STARKCORE_OK) {
                cJSON_Delete(object);
                return NULL;
            }
            value = castNode(member, depth + 1);
            if (value == NULL) {
                free(camel);
                cJSON_Delete(object);
                return NULL;
            }
            /* python dict comprehension: a later duplicate camel key replaces the earlier one */
            if (cJSON_GetObjectItemCaseSensitive(object, camel) != NULL) {
                cJSON_ReplaceItemInObjectCaseSensitive(object, camel, value);
            } else {
                cJSON_AddItemToObject(object, camel, value);
            }
            free(camel);
        }
        return object;
    }
    if (cJSON_IsArray(node)) {
        cJSON *array = cJSON_CreateArray();
        const cJSON *element;
        if (array == NULL) {
            return NULL;
        }
        cJSON_ArrayForEach(element, node) {
            cJSON *value = castNode(element, depth + 1);
            if (value == NULL) {
                cJSON_Delete(array);
                return NULL;
            }
            cJSON_AddItemToArray(array, value);
        }
        return array;
    }
    return cJSON_Duplicate(node, 1);
}

int starkcore_api_cast(const starkcore_json *json, starkcore_json **out)
{
    cJSON *result;
    if (json == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    result = castNode(STARKCORE_TO_CONST_CJSON(json), 0);
    if (result == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    *out = STARKCORE_FROM_CJSON(result);
    return STARKCORE_OK;
}

/* from_api_json's first step: top-level keys only, values untouched */
int starkcore_api_uncast(const starkcore_json *json, starkcore_json **out)
{
    const cJSON *source;
    cJSON *object;
    const cJSON *member;

    if (json == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    source = STARKCORE_TO_CONST_CJSON(json);
    if (!cJSON_IsObject(source)) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    object = cJSON_CreateObject();
    if (object == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    cJSON_ArrayForEach(member, source) {
        char *snake = NULL;
        cJSON *copy;
        if (starkcore_case_camel_to_snake(member->string, &snake) != STARKCORE_OK) {
            cJSON_Delete(object);
            return STARKCORE_ERROR_MEMORY;
        }
        copy = cJSON_Duplicate(member, 1);
        if (copy == NULL) {
            free(snake);
            cJSON_Delete(object);
            return STARKCORE_ERROR_MEMORY;
        }
        /* python dict comprehension: two camel keys can snake to one name, and
           the later value wins. castNode already handles the mirror image. */
        if (cJSON_GetObjectItemCaseSensitive(object, snake) != NULL) {
            cJSON_ReplaceItemInObjectCaseSensitive(object, snake, copy);
        } else {
            cJSON_AddItemToObject(object, snake, copy);
        }
        free(snake);
    }
    *out = STARKCORE_FROM_CJSON(object);
    return STARKCORE_OK;
}
