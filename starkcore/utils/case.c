/*
 * case.py. The pattern there is (?<!^)(?=[A-Z0-9]): a separator goes before
 * every capital letter or digit that is not the first character, then the
 * whole string is lowercased. So "boletoV2" is "boleto_v_2" and "taxID" is
 * "tax_i_d" - not pretty, but it is what the API keys are derived from.
 */

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "../internal.h"

static int splitCamel(const char *string, char separator, char **out)
{
    size_t length = 0;
    size_t capacity = 0;
    char *buffer = NULL;
    size_t index;

    if (string == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    for (index = 0; string[index] != '\0'; index++) {
        unsigned char character = (unsigned char)string[index];
        char lowered;
        if (index > 0 && ((character >= 'A' && character <= 'Z') || (character >= '0' && character <= '9'))) {
            if (starkcoreAppend(&buffer, &length, &capacity, &separator, 1) != STARKCORE_OK) {
                free(buffer);
                return STARKCORE_ERROR_MEMORY;
            }
        }
        lowered = (char)tolower(character);
        if (starkcoreAppend(&buffer, &length, &capacity, &lowered, 1) != STARKCORE_OK) {
            free(buffer);
            return STARKCORE_ERROR_MEMORY;
        }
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

int starkcore_case_camel_to_snake(const char *string, char **out)
{
    return splitCamel(string, '_', out);
}

int starkcore_case_camel_to_kebab(const char *string, char **out)
{
    return splitCamel(string, '-', out);
}

/*
 * python's str.title() on one segment: a letter that follows an uncased
 * character (start of string, digit, punctuation) is uppercased, a letter that
 * follows a cased one is lowercased. "b2c" therefore titles to "B2C".
 */
int starkcoreTitleSegment(const char *segment, size_t length, char **buffer, size_t *bufferLength, size_t *capacity)
{
    size_t index;
    int previousCased = 0;
    for (index = 0; index < length; index++) {
        unsigned char character = (unsigned char)segment[index];
        char emitted = (char)character;
        int cased = isalpha(character) != 0;
        if (cased) {
            emitted = (char)(previousCased ? tolower(character) : toupper(character));
        }
        if (starkcoreAppend(buffer, bufferLength, capacity, &emitted, 1) != STARKCORE_OK) {
            return STARKCORE_ERROR_MEMORY;
        }
        previousCased = cased;
    }
    return STARKCORE_OK;
}

int starkcore_case_snake_to_camel(const char *string, char **out)
{
    size_t length = 0;
    size_t capacity = 0;
    char *buffer = NULL;
    const char *cursor;
    const char *segment;
    int first = 1;

    if (string == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    segment = string;
    for (cursor = string; ; cursor++) {
        if (*cursor != '_' && *cursor != '\0') {
            continue;
        }
        {
            size_t segmentLength = (size_t)(cursor - segment);
            int status;
            if (first) {
                status = starkcoreAppend(&buffer, &length, &capacity, segment, segmentLength);
                first = 0;
            } else {
                status = starkcoreTitleSegment(segment, segmentLength, &buffer, &length, &capacity);
            }
            if (status != STARKCORE_OK) {
                free(buffer);
                return status;
            }
        }
        if (*cursor == '\0') {
            break;
        }
        segment = cursor + 1;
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
