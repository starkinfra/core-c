/*
 * Growable buffers and locale-independent number formatting.
 *
 * printf's %f and %g write the locale's decimal separator, which under pt_BR
 * is a comma. Nothing that reaches the wire or a signed message may depend on
 * that, so integers are printed with %d-family conversions only and floats are
 * assembled from digits we extract ourselves.
 */

#include <locale.h>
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

/*
 * Whether a DOM double may be printed as python would print an int. cJSON's
 * DOM has one numeric type, so this is the only signal available; 2^53 is where
 * the promise in starkcore.h ("exact for integers below 2^53") ends and a
 * double stops being able to name every integer.
 *
 * Negative zero is excluded: python only ever produces -0.0 from a float, and
 * str(-0.0) is "-0.0", never "-0".
 */
int starkcoreIsIntegral(double value)
{
    if (value != value || value > 9007199254740992.0 || value < -9007199254740992.0) {
        return 0;
    }
    if (value == 0 && 1.0 / value < 0) {
        return 0;
    }
    return floor(value) == value;
}

/* An integral double as python prints an int: digits only, no radix character,
   so no locale can reach it. */
int starkcoreFormatIntegral(double value, char *out, size_t capacity)
{
    char digits[32];
    size_t count = 0;
    size_t length = 0;
    double magnitude = value < 0 ? -value : value;

    if (!starkcoreIsIntegral(value)) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    while (magnitude >= 1.0) {
        double quotient = floor(magnitude / 10.0);
        digits[count++] = (char)('0' + (int)(magnitude - quotient * 10.0));
        magnitude = quotient;
    }
    if (count == 0) {
        digits[count++] = '0';
    }
    if (count + (value < 0 ? 1u : 0u) + 1u > capacity) {
        return STARKCORE_ERROR_MEMORY;
    }
    if (value < 0) {
        out[length++] = '-';
    }
    while (count > 0) {
        out[length++] = digits[--count];
    }
    out[length] = '\0';
    return STARKCORE_OK;
}

/*
 * A JSON number token to a double, whatever LC_NUMERIC says.
 *
 * JSON always spells the radix '.' (RFC 8259 6), but strtod reads the locale's
 * separator and stops at anything else, so under pt_BR it truncates "1.5" to 1.
 * Correct rounding of an arbitrary decimal literal is libc's job and hand-rolled
 * digit accumulation gets it wrong in the last bit, so the radix is rewritten
 * into the locale's own separator and strtod still does the arithmetic.
 */
int starkcoreParseNumberPython(const char *text, size_t length, double *out)
{
    char copy[512];
    const char *separator = localeconv()->decimal_point;
    size_t separatorLength = separator == NULL ? 0 : strlen(separator);
    size_t written = 0;
    size_t index;
    char *end = NULL;

    if (text == NULL || out == NULL || separatorLength == 0) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    for (index = 0; index < length; index++) {
        const char *bytes = text + index;
        size_t count = 1;
        if (text[index] == '.') {
            bytes = separator;
            count = separatorLength;
        }
        if (written + count + 1 > sizeof(copy)) {
            return STARKCORE_ERROR_ENCODING;
        }
        memcpy(copy + written, bytes, count);
        written += count;
    }
    copy[written] = '\0';
    *out = strtod(copy, &end);
    /* The token was already accepted as a JSON number, so a short read means
       the rewrite went wrong rather than the input being malformed. */
    if (end != copy + written) {
        return STARKCORE_ERROR_ENCODING;
    }
    return STARKCORE_OK;
}

/*
 * Overwrite through a volatile pointer so the store is an access to a volatile
 * object, which no conforming optimizer may drop - the plain memset before a
 * free that CWE-14 and CERT MSC06-C describe as deletable.
 */
void starkcoreScrub(void *memory, size_t length)
{
    volatile unsigned char *cursor = (volatile unsigned char *)memory;
    if (memory == NULL) {
        return;
    }
    while (length-- > 0) {
        *cursor++ = 0;
    }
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
