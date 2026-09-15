#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "../internal.h"

static int sameName(const char *left, const char *right)
{
    while (*left != '\0' && *right != '\0') {
        if (tolower((unsigned char)*left) != tolower((unsigned char)*right)) {
            return 0;
        }
        left++;
        right++;
    }
    return *left == *right;
}

int starkcore_headers_new(starkcore_headers **out)
{
    starkcore_headers *headers;
    if (out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    headers = (starkcore_headers *)calloc(1, sizeof(*headers));
    if (headers == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    *out = headers;
    return STARKCORE_OK;
}

int starkcore_headers_set(starkcore_headers *headers, const char *name, const char *value)
{
    int index;
    char *copy;

    if (headers == NULL || name == NULL || value == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    copy = starkcoreStrdup(value);
    if (copy == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    for (index = 0; index < headers->count; index++) {
        if (sameName(headers->names[index], name)) {
            free(headers->values[index]);
            headers->values[index] = copy;
            return STARKCORE_OK;
        }
    }
    if (headers->count == headers->capacity) {
        int next = headers->capacity == 0 ? 8 : headers->capacity * 2;
        char **names = (char **)realloc(headers->names, (size_t)next * sizeof(char *));
        char **values;
        if (names == NULL) {
            free(copy);
            return STARKCORE_ERROR_MEMORY;
        }
        headers->names = names;
        values = (char **)realloc(headers->values, (size_t)next * sizeof(char *));
        if (values == NULL) {
            free(copy);
            return STARKCORE_ERROR_MEMORY;
        }
        headers->values = values;
        headers->capacity = next;
    }
    headers->names[headers->count] = starkcoreStrdup(name);
    if (headers->names[headers->count] == NULL) {
        free(copy);
        return STARKCORE_ERROR_MEMORY;
    }
    headers->values[headers->count] = copy;
    headers->count++;
    return STARKCORE_OK;
}

const char *starkcore_headers_get(const starkcore_headers *headers, const char *name)
{
    int index;
    if (headers == NULL || name == NULL) {
        return NULL;
    }
    for (index = 0; index < headers->count; index++) {
        if (sameName(headers->names[index], name)) {
            return headers->values[index];
        }
    }
    return NULL;
}

int starkcore_headers_count(const starkcore_headers *headers)
{
    return headers == NULL ? 0 : headers->count;
}

const char *starkcore_headers_name_at(const starkcore_headers *headers, int index)
{
    if (headers == NULL || index < 0 || index >= headers->count) {
        return NULL;
    }
    return headers->names[index];
}

const char *starkcore_headers_value_at(const starkcore_headers *headers, int index)
{
    if (headers == NULL || index < 0 || index >= headers->count) {
        return NULL;
    }
    return headers->values[index];
}

int starkcoreHeadersClone(const starkcore_headers *headers, starkcore_headers **out)
{
    starkcore_headers *copy = NULL;
    int index;
    int status = starkcore_headers_new(&copy);
    if (status != STARKCORE_OK) {
        return status;
    }
    for (index = 0; headers != NULL && index < headers->count; index++) {
        status = starkcore_headers_set(copy, headers->names[index], headers->values[index]);
        if (status != STARKCORE_OK) {
            starkcore_headers_free(copy);
            return status;
        }
    }
    *out = copy;
    return STARKCORE_OK;
}

void starkcore_headers_free(starkcore_headers *headers)
{
    int index;
    if (headers == NULL) {
        return;
    }
    for (index = 0; index < headers->count; index++) {
        free(headers->names[index]);
        free(headers->values[index]);
    }
    free(headers->names);
    free(headers->values);
    free(headers);
}
