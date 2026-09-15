/*
 * Growable buffers and locale-independent number formatting.
 *
 * printf's %f and %g write the locale's decimal separator, which under pt_BR
 * is a comma. Nothing that reaches the wire or a signed message may depend on
 * that, so integers are printed with %d-family conversions only and floats are
 * assembled from digits we extract ourselves.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../internal.h"

char *starkcoreStrndup(const char *string, size_t length)
{
    char *copy;
    if (string == NULL) {
        return NULL;
    }
    copy = (char *)malloc(length + 1);
    if (copy == NULL) {
        return NULL;
    }
    memcpy(copy, string, length);
    copy[length] = '\0';
    return copy;
}

char *starkcoreStrdup(const char *string)
{
    return string == NULL ? NULL : starkcoreStrndup(string, strlen(string));
}

int starkcoreAppend(char **buffer, size_t *length, size_t *capacity, const char *bytes, size_t count)
{
    if (*length + count + 1 > *capacity) {
        size_t next = *capacity == 0 ? 64 : *capacity;
        char *grown;
        while (next < *length + count + 1) {
            next *= 2;
        }
        grown = (char *)realloc(*buffer, next);
        if (grown == NULL) {
            return STARKCORE_ERROR_MEMORY;
        }
        *buffer = grown;
        *capacity = next;
    }
    if (count > 0) {
        memcpy(*buffer + *length, bytes, count);
    }
    *length += count;
    (*buffer)[*length] = '\0';
    return STARKCORE_OK;
}

int starkcoreAppendString(char **buffer, size_t *length, size_t *capacity, const char *string)
{
    if (string == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    return starkcoreAppend(buffer, length, capacity, string, strlen(string));
}

int starkcoreIsIntegral(double value)
{
    if (value != value || value > 1e15 || value < -1e15) {
        return 0;
    }
    return floor(value) == value;
}

/* Shortest digit string that round-trips, plus its decimal exponent. */
static int shortestDigits(double magnitude, char *digits, size_t capacity, int *decimalPoint)
{
    int precision;
    for (precision = 1; precision <= 17; precision++) {
        char scientific[64];
        char *cursor;
        char *exponentText;
        size_t count = 0;
        snprintf(scientific, sizeof(scientific), "%.*e", precision - 1, magnitude);
        if (strtod(scientific, NULL) != magnitude && precision < 17) {
            continue;
        }
        exponentText = strchr(scientific, 'e');
        if (exponentText == NULL) {
            return STARKCORE_ERROR_INTERNAL;
        }
        for (cursor = scientific; cursor < exponentText && count + 1 < capacity; cursor++) {
            if (*cursor >= '0' && *cursor <= '9') {
                digits[count++] = *cursor;
            }
        }
        digits[count] = '\0';
        /* trailing zeros carry no information and python drops them */
        while (count > 1 && digits[count - 1] == '0') {
            digits[--count] = '\0';
        }
        *decimalPoint = atoi(exponentText + 1) + 1;
        return STARKCORE_OK;
    }
    return STARKCORE_ERROR_INTERNAL;
}

/*
 * python's repr(float): shortest round-trip digits, positional notation when
 * the decimal exponent is in [-4, 16), otherwise scientific with a signed
 * exponent of at least two digits; an integral value keeps a trailing ".0".
 */
int starkcoreFormatNumberPython(double value, char *out, size_t capacity)
{
    char digits[32];
    int decimalPoint = 0;
    int negative = value < 0 || (value == 0 && 1.0 / value < 0);
    double magnitude = negative ? -value : value;
    size_t length = 0;
    int status;

    if (value != value) {
        snprintf(out, capacity, "NaN");
        return STARKCORE_OK;
    }
    if (magnitude == HUGE_VAL) {
        snprintf(out, capacity, "%sInfinity", negative ? "-" : "");
        return STARKCORE_OK;
    }
    if (magnitude == 0) {
        snprintf(out, capacity, "%s0.0", negative ? "-" : "");
        return STARKCORE_OK;
    }
    status = shortestDigits(magnitude, digits, sizeof(digits), &decimalPoint);
    if (status != STARKCORE_OK) {
        return status;
    }
    if (negative) {
        out[length++] = '-';
    }
    {
        int digitCount = (int)strlen(digits);
        int exponent = decimalPoint - 1;
        if (exponent < -4 || exponent >= 16) {
            int written = snprintf(out + length, capacity - length, "%c", digits[0]);
            length += (size_t)written;
            if (digitCount > 1) {
                written = snprintf(out + length, capacity - length, ".%s", digits + 1);
                length += (size_t)written;
            }
            snprintf(out + length, capacity - length, "e%c%02d", exponent < 0 ? '-' : '+', exponent < 0 ? -exponent : exponent);
            return STARKCORE_OK;
        }
        if (decimalPoint <= 0) {
            int zeros = -decimalPoint;
            int written = snprintf(out + length, capacity - length, "0.");
            length += (size_t)written;
            while (zeros-- > 0 && length + 1 < capacity) {
                out[length++] = '0';
            }
            snprintf(out + length, capacity - length, "%s", digits);
            return STARKCORE_OK;
        }
        if (decimalPoint >= digitCount) {
            int zeros = decimalPoint - digitCount;
            int written = snprintf(out + length, capacity - length, "%s", digits);
            length += (size_t)written;
            while (zeros-- > 0 && length + 1 < capacity) {
                out[length++] = '0';
            }
            snprintf(out + length, capacity - length, ".0");
            return STARKCORE_OK;
        }
        snprintf(out + length, capacity - length, "%.*s.%s", decimalPoint, digits, digits + decimalPoint);
    }
    return STARKCORE_OK;
}
