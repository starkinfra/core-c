/*
 * url.py, followed exactly: the query is api-cast (camelCase keys, nulls
 * dropped), each "expand" item is re-camelCased, every value goes through
 * str() with lists comma-joined, and the pairs are percent-encoded the way
 * urllib.parse.urlencode does with its quote_plus default. So booleans arrive
 * as "True"/"False", commas as %2C and spaces as '+'.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../internal.h"

static int valueToString(const cJSON *value, char **buffer, size_t *length, size_t *capacity)
{
    if (cJSON_IsArray(value)) {
        const cJSON *element;
        int first = 1;
        cJSON_ArrayForEach(element, value) {
            int status;
            if (!first && starkcoreAppend(buffer, length, capacity, ",", 1) != STARKCORE_OK) {
                return STARKCORE_ERROR_MEMORY;
            }
            first = 0;
            status = valueToString(element, buffer, length, capacity);
            if (status != STARKCORE_OK) {
                return status;
            }
        }
        return STARKCORE_OK;
    }
    if (cJSON_IsString(value)) {
        return starkcoreAppendString(buffer, length, capacity, value->valuestring);
    }
    if (cJSON_IsTrue(value)) {
        return starkcoreAppendString(buffer, length, capacity, "True");
    }
    if (cJSON_IsFalse(value)) {
        return starkcoreAppendString(buffer, length, capacity, "False");
    }
    if (cJSON_IsNull(value)) {
        return starkcoreAppendString(buffer, length, capacity, "None");
    }
    if (cJSON_IsNumber(value)) {
        char text[64];
        /* str(int) for anything a double still names exactly, str(float)
           otherwise. Neither route touches a radix character, so no locale can
           reach the query string; %.0f used to serve the first case, and the
           cut-off below 2^53 turned an id into "5656565656565656.0". */
        if (starkcoreIsIntegral(value->valuedouble)) {
            if (starkcoreFormatIntegral(value->valuedouble, text, sizeof(text)) != STARKCORE_OK) {
                return STARKCORE_ERROR_INTERNAL;
            }
        } else if (starkcoreFormatNumberPython(value->valuedouble, text, sizeof(text)) != STARKCORE_OK) {
            return STARKCORE_ERROR_INTERNAL;
        }
        return starkcoreAppendString(buffer, length, capacity, text);
    }
    /* python would print the dict's repr; no sane query carries one, so emit JSON */
    {
        char *printed = cJSON_PrintUnformatted(value);
        int status;
        if (printed == NULL) {
            return STARKCORE_ERROR_MEMORY;
        }
        status = starkcoreAppendString(buffer, length, capacity, printed);
        cJSON_free(printed);
        return status;
    }
}

/* urllib.parse.quote_plus with the default safe set */
static int quotePlus(const char *text, char **buffer, size_t *length, size_t *capacity)
{
    static const char hex[] = "0123456789ABCDEF";
    const unsigned char *cursor;
    if (text == NULL) {
        return STARKCORE_OK;
    }
    for (cursor = (const unsigned char *)text; *cursor != '\0'; cursor++) {
        unsigned char character = *cursor;
        int status;
        if ((character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z')
            || (character >= '0' && character <= '9') || character == '_' || character == '.'
            || character == '-' || character == '~') {
            status = starkcoreAppend(buffer, length, capacity, (const char *)cursor, 1);
        } else if (character == ' ') {
            status = starkcoreAppend(buffer, length, capacity, "+", 1);
        } else {
            char escaped[3];
            escaped[0] = '%';
            escaped[1] = hex[character >> 4];
            escaped[2] = hex[character & 0x0f];
            status = starkcoreAppend(buffer, length, capacity, escaped, 3);
        }
        if (status != STARKCORE_OK) {
            return status;
        }
    }
    return STARKCORE_OK;
}

int starkcore_url_encode(const starkcore_json *query, char **out)
{
    starkcore_json *cast = NULL;
    cJSON *params;
    cJSON *expand;
    const cJSON *member;
    char *buffer = NULL;
    size_t length = 0;
    size_t capacity = 0;
    int status;

    if (out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (query == NULL || starkcoreJsonIsFalsy(query)) {
        *out = starkcoreStrdup("");
        return *out == NULL ? STARKCORE_ERROR_MEMORY : STARKCORE_OK;
    }
    status = starkcore_api_cast(query, &cast);
    if (status != STARKCORE_OK) {
        return status;
    }
    params = STARKCORE_TO_CJSON(cast);
    /* url.py iterates params.items(), so anything but a mapping raises there.
       Here the members of an array carry no name and the encoder would walk
       into a NULL key, so a non-object query is refused at the boundary. */
    if (!cJSON_IsObject(params)) {
        starkcore_json_free(cast);
        return STARKCORE_ERROR_ARGUMENT;
    }

    expand = cJSON_GetObjectItemCaseSensitive(params, "expand");
    if (cJSON_IsArray(expand)) {
        cJSON *item;
        cJSON_ArrayForEach(item, expand) {
            char *camel = NULL;
            if (!cJSON_IsString(item)) {
                continue;
            }
            if (starkcore_case_snake_to_camel(item->valuestring, &camel) != STARKCORE_OK) {
                starkcore_json_free(cast);
                return STARKCORE_ERROR_MEMORY;
            }
            cJSON_free(item->valuestring);
            item->valuestring = (char *)cJSON_malloc(strlen(camel) + 1);
            if (item->valuestring == NULL) {
                free(camel);
                starkcore_json_free(cast);
                return STARKCORE_ERROR_MEMORY;
            }
            strcpy(item->valuestring, camel);
            free(camel);
        }
    }

    cJSON_ArrayForEach(member, params) {
        char *value = NULL;
        size_t valueLength = 0;
        size_t valueCapacity = 0;
        /* Defence in depth behind the object check above. */
        if (member->string == NULL) {
            continue;
        }
        status = starkcoreAppend(&buffer, &length, &capacity, length == 0 ? "?" : "&", 1);
        if (status == STARKCORE_OK) { status = quotePlus(member->string, &buffer, &length, &capacity); }
        if (status == STARKCORE_OK) { status = starkcoreAppend(&buffer, &length, &capacity, "=", 1); }
        if (status == STARKCORE_OK) { status = valueToString(member, &value, &valueLength, &valueCapacity); }
        if (status == STARKCORE_OK) { status = quotePlus(value == NULL ? "" : value, &buffer, &length, &capacity); }
        free(value);
        if (status != STARKCORE_OK) {
            free(buffer);
            starkcore_json_free(cast);
            return status;
        }
    }
    starkcore_json_free(cast);
    if (buffer == NULL) {
        buffer = starkcoreStrdup("");
        if (buffer == NULL) {
            return STARKCORE_ERROR_MEMORY;
        }
    }
    *out = buffer;
    return STARKCORE_OK;
}
