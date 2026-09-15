/* The wire date forms of api.py:22-26 and the three shapes checks.py accepts. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../internal.h"

int starkcore_datetime_format(int year, int month, int day, int hour, int minute, int second, char **out)
{
    char text[40];
    if (out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    snprintf(text, sizeof(text), "%04d-%02d-%02dT%02d:%02d:%02d+00:00", year, month, day, hour, minute, second);
    *out = starkcoreStrdup(text);
    return *out == NULL ? STARKCORE_ERROR_MEMORY : STARKCORE_OK;
}

int starkcore_date_format(int year, int month, int day, char **out)
{
    char text[20];
    if (out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    snprintf(text, sizeof(text), "%04d-%02d-%02d", year, month, day);
    *out = starkcoreStrdup(text);
    return *out == NULL ? STARKCORE_ERROR_MEMORY : STARKCORE_OK;
}

static int readDigits(const char *text, size_t count, int *out)
{
    size_t index;
    int value = 0;
    for (index = 0; index < count; index++) {
        if (text[index] < '0' || text[index] > '9') {
            return 0;
        }
        value = value * 10 + (text[index] - '0');
    }
    *out = value;
    return 1;
}

int starkcore_datetime_parse(const char *string, int *year, int *month, int *day, int *hour, int *minute, int *second, int *out_has_time)
{
    size_t length;
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;

    if (string == NULL || year == NULL || month == NULL || day == NULL || hour == NULL || minute == NULL || second == NULL || out_has_time == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    length = strlen(string);
    if (length < 10 || string[4] != '-' || string[7] != '-'
        || !readDigits(string, 4, &y) || !readDigits(string + 5, 2, &mo) || !readDigits(string + 8, 2, &d)) {
        return STARKCORE_ERROR_ENCODING;
    }
    if (mo < 1 || mo > 12 || d < 1 || d > 31) {
        return STARKCORE_ERROR_ENCODING;
    }
    if (length == 10) {
        *year = y; *month = mo; *day = d; *hour = 0; *minute = 0; *second = 0; *out_has_time = 0;
        return STARKCORE_OK;
    }
    /* %Y-%m-%dT%H:%M:%S[.%f]+00:00 */
    if (length < 25 || string[10] != 'T' || string[13] != ':' || string[16] != ':'
        || !readDigits(string + 11, 2, &h) || !readDigits(string + 14, 2, &mi) || !readDigits(string + 17, 2, &s)) {
        return STARKCORE_ERROR_ENCODING;
    }
    if (h > 23 || mi > 59 || s > 59) {
        return STARKCORE_ERROR_ENCODING;
    }
    {
        const char *rest = string + 19;
        if (*rest == '.') {
            size_t digits = 0;
            rest++;
            while (rest[digits] >= '0' && rest[digits] <= '9') {
                digits++;
            }
            if (digits < 1 || digits > 6) {
                return STARKCORE_ERROR_ENCODING;
            }
            rest += digits;
        }
        if (strcmp(rest, "+00:00") != 0) {
            return STARKCORE_ERROR_ENCODING;
        }
    }
    *year = y; *month = mo; *day = d; *hour = h; *minute = mi; *second = s; *out_has_time = 1;
    return STARKCORE_OK;
}

int starkcore_datetime_is_masked(const char *string)
{
    return string != NULL && strchr(string, '*') != NULL;
}
