/*
 * request._authentication_headers, exactly:
 *
 *   access_time = str(time())
 *   message     = "{access_id}:{access_time}:{body}"
 *   signature   = Ecdsa.sign(message, privateKey).toBase64()
 *
 * The body signed here must be the body written to the socket. Nothing in
 * this file re-serializes anything.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../internal.h"

#if defined(_WIN32)
#  include <windows.h>
#else
#  include <sys/time.h>
#endif

static void nowUnix(long long *seconds, int *microseconds)
{
#if defined(_WIN32)
    FILETIME fileTime;
    ULARGE_INTEGER ticks;
    GetSystemTimeAsFileTime(&fileTime);
    ticks.LowPart = fileTime.dwLowDateTime;
    ticks.HighPart = fileTime.dwHighDateTime;
    /* 100ns ticks since 1601-01-01 to seconds since 1970-01-01 */
    ticks.QuadPart -= 116444736000000000ULL;
    *seconds = (long long)(ticks.QuadPart / 10000000ULL);
    *microseconds = (int)((ticks.QuadPart % 10000000ULL) / 10ULL);
#else
    struct timeval now;
    gettimeofday(&now, NULL);
    *seconds = (long long)now.tv_sec;
    *microseconds = (int)now.tv_usec;
#endif
}

int starkcore_auth_access_time(int style, char **out)
{
    long long seconds = 0;
    int microseconds = 0;
    char text[40];

    if (out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (style != STARKCORE_ACCESS_TIME_FRACTIONAL && style != STARKCORE_ACCESS_TIME_SECONDS) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    nowUnix(&seconds, &microseconds);
    if (style == STARKCORE_ACCESS_TIME_SECONDS) {
        snprintf(text, sizeof(text), "%lld", seconds);
    } else {
        /* two integers joined by a literal '.', never %f: the locale cannot
           turn this into a comma. Trailing zeros go, as python's repr drops
           them, but at least one fractional digit stays. */
        size_t length;
        snprintf(text, sizeof(text), "%lld.%06d", seconds, microseconds);
        length = strlen(text);
        while (length > 2 && text[length - 1] == '0' && text[length - 2] != '.') {
            text[--length] = '\0';
        }
    }
    *out = starkcoreStrdup(text);
    return *out == NULL ? STARKCORE_ERROR_MEMORY : STARKCORE_OK;
}

int starkcore_auth_message(const starkcore_user *user, const char *access_time, const char *body, size_t body_len,
                           char **out, size_t *out_len)
{
    char *buffer = NULL;
    size_t length = 0;
    size_t capacity = 0;
    int status;

    if (user == NULL || access_time == NULL || out == NULL || (body == NULL && body_len > 0)) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (user->accessId == NULL) {
        return STARKCORE_ERROR_USER;
    }
    status = starkcoreAppendString(&buffer, &length, &capacity, user->accessId);
    if (status == STARKCORE_OK) { status = starkcoreAppend(&buffer, &length, &capacity, ":", 1); }
    if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &length, &capacity, access_time); }
    if (status == STARKCORE_OK) { status = starkcoreAppend(&buffer, &length, &capacity, ":", 1); }
    if (status == STARKCORE_OK) { status = starkcoreAppend(&buffer, &length, &capacity, body == NULL ? "" : body, body_len); }
    if (status != STARKCORE_OK) {
        free(buffer);
        return status;
    }
    *out = buffer;
    if (out_len != NULL) {
        *out_len = length;
    }
    return STARKCORE_OK;
}

int starkcore_auth_sign(const starkcore_user *user, const char *message, size_t message_len, char **out)
{
    starkecdsa_signature *signature = NULL;
    char *base64 = NULL;
    char *copy;

    if (user == NULL || message == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (user->key == NULL) {
        return STARKCORE_ERROR_USER;
    }
    if (starkecdsa_sign((const unsigned char *)message, message_len, user->key, &signature) != STARKECDSA_OK) {
        return STARKCORE_ERROR_INTERNAL;
    }
    if (starkecdsa_signature_to_base64(signature, 0, &base64) != STARKECDSA_OK) {
        starkecdsa_signature_free(signature);
        return STARKCORE_ERROR_INTERNAL;
    }
    starkecdsa_signature_free(signature);
    /* re-own the string so starkcore_free is always the right release call */
    copy = starkcoreStrdup(base64);
    starkecdsa_free(base64);
    if (copy == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    *out = copy;
    return STARKCORE_OK;
}

int starkcore_auth_headers_at(const starkcore_user *user, const char *access_time, const char *body, size_t body_len,
                              starkcore_headers **out)
{
    starkcore_headers *headers = NULL;
    char *message = NULL;
    size_t messageLength = 0;
    char *signature = NULL;
    int status;

    if (user == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    status = starkcore_headers_new(&headers);
    if (status != STARKCORE_OK) {
        return status;
    }
    /* a PublicUser gets no Access-* headers at all (request.py:83-84) */
    if (user->type == STARKCORE_USER_PUBLIC) {
        *out = headers;
        return STARKCORE_OK;
    }
    if (access_time == NULL) {
        starkcore_headers_free(headers);
        return STARKCORE_ERROR_ARGUMENT;
    }
    status = starkcore_auth_message(user, access_time, body, body_len, &message, &messageLength);
    if (status == STARKCORE_OK) { status = starkcore_auth_sign(user, message, messageLength, &signature); }
    if (status == STARKCORE_OK) { status = starkcore_headers_set(headers, "Access-Id", user->accessId); }
    if (status == STARKCORE_OK) { status = starkcore_headers_set(headers, "Access-Time", access_time); }
    if (status == STARKCORE_OK) { status = starkcore_headers_set(headers, "Access-Signature", signature); }
    free(message);
    free(signature);
    if (status != STARKCORE_OK) {
        starkcore_headers_free(headers);
        return status;
    }
    *out = headers;
    return STARKCORE_OK;
}

int starkcore_auth_headers(const starkcore_user *user, int style, const char *body, size_t body_len, starkcore_headers **out)
{
    char *accessTime = NULL;
    int status;

    if (user == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (user->type == STARKCORE_USER_PUBLIC) {
        return starkcore_headers_new(out);
    }
    status = starkcore_auth_access_time(style, &accessTime);
    if (status != STARKCORE_OK) {
        return status;
    }
    status = starkcore_auth_headers_at(user, accessTime, body, body_len, out);
    free(accessTime);
    return status;
}

int starkcore_auth_verify(const char *public_key_pem, const char *content, size_t content_len, const char *signature_base64)
{
    starkecdsa_public_key *key = NULL;
    starkecdsa_signature *signature = NULL;
    int status;

    if (public_key_pem == NULL || content == NULL || signature_base64 == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (starkecdsa_public_key_from_pem(public_key_pem, &key) != STARKECDSA_OK) {
        return STARKCORE_ERROR_ENCODING;
    }
    if (starkecdsa_signature_from_base64(signature_base64, 0, &signature) != STARKECDSA_OK) {
        starkecdsa_public_key_free(key);
        return STARKCORE_ERROR_SIGNATURE;
    }
    status = starkecdsa_verify((const unsigned char *)content, content_len, signature, key) == STARKECDSA_OK
             ? STARKCORE_OK : STARKCORE_ERROR_SIGNATURE;
    starkecdsa_signature_free(signature);
    starkecdsa_public_key_free(key);
    return status;
}
