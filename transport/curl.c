/*
 * The optional libcurl transport. Compiled only with STARKCORE_WITH_CURL and
 * shipped as its own archive, so a host that brings its own HTTP stack never
 * links libcurl. One easy handle per call and no state of its own, so it is
 * reentrant. curl_global_init is the host's job, once, before threads start,
 * as libcurl documents; a host that skips it gets libcurl's lazy init.
 */

#include <stdlib.h>
#include <string.h>
#include <curl/curl.h>
#include "starkcore.h"

typedef struct {
    unsigned char *data;
    size_t length;
    int failed;
} Body;

static size_t appendBody(char *chunk, size_t size, size_t count, void *userdata)
{
    Body *body = (Body *)userdata;
    size_t bytes = size * count;
    unsigned char *grown;

    if (body->failed) {
        return 0;
    }
    grown = (unsigned char *)realloc(body->data, body->length + bytes + 1);
    if (grown == NULL) {
        body->failed = 1;
        return 0;
    }
    memcpy(grown + body->length, chunk, bytes);
    body->data = grown;
    body->length += bytes;
    body->data[body->length] = '\0';
    return bytes;
}

/* One header line per call, CRLF included; the status line and the blank
   line carry no colon and are skipped. */
static size_t appendHeader(char *line, size_t size, size_t count, void *userdata)
{
    starkcore_headers *headers = (starkcore_headers *)userdata;
    size_t bytes = size * count;
    const char *colon = (const char *)memchr(line, ':', bytes);
    const char *valueStart;
    const char *valueEnd;
    char *name;
    char *value;

    if (colon == NULL) {
        return bytes;
    }
    valueStart = colon + 1;
    valueEnd = line + bytes;
    while (valueStart < valueEnd && (*valueStart == ' ' || *valueStart == '\t')) {
        valueStart++;
    }
    while (valueEnd > valueStart && (valueEnd[-1] == '\r' || valueEnd[-1] == '\n' || valueEnd[-1] == ' ')) {
        valueEnd--;
    }
    name = (char *)malloc((size_t)(colon - line) + 1);
    value = (char *)malloc((size_t)(valueEnd - valueStart) + 1);
    if (name == NULL || value == NULL) {
        free(name);
        free(value);
        return 0;
    }
    memcpy(name, line, (size_t)(colon - line));
    name[colon - line] = '\0';
    memcpy(value, valueStart, (size_t)(valueEnd - valueStart));
    value[valueEnd - valueStart] = '\0';
    starkcore_headers_set(headers, name, value);
    free(name);
    free(value);
    return bytes;
}

static const char *methodName(int method)
{
    switch (method) {
    case STARKCORE_METHOD_POST:
        return "POST";
    case STARKCORE_METHOD_PUT:
        return "PUT";
    case STARKCORE_METHOD_PATCH:
        return "PATCH";
    case STARKCORE_METHOD_DELETE:
        return "DELETE";
    default:
        return "GET";
    }
}

static struct curl_slist *buildHeaderList(const starkcore_headers *headers, int *failed)
{
    struct curl_slist *list = NULL;
    int count = headers == NULL ? 0 : starkcore_headers_count(headers);
    int index;

    for (index = 0; index < count; index++) {
        const char *name = starkcore_headers_name_at(headers, index);
        const char *value = starkcore_headers_value_at(headers, index);
        size_t length = strlen(name) + 2 + strlen(value) + 1;
        char *line = (char *)malloc(length);
        struct curl_slist *grown;
        if (line == NULL) {
            *failed = 1;
            return list;
        }
        memcpy(line, name, strlen(name));
        memcpy(line + strlen(name), ": ", 2);
        memcpy(line + strlen(name) + 2, value, strlen(value) + 1);
        grown = curl_slist_append(list, line);
        free(line);
        if (grown == NULL) {
            *failed = 1;
            return list;
        }
        list = grown;
    }
    /* libcurl would otherwise add "Expect: 100-continue" to larger bodies and
       a form Content-Type to any body; the signed request has neither.

       Through a temporary, exactly as the loop above does. Assigning the result
       straight into list loses the whole built chain when curl_slist_append
       returns NULL - it leaves its input untouched - and *failed stays 0, so the
       caller went on to send the request with CURLOPT_HTTPHEADER set to NULL:
       every Access-* header dropped, the body still on the wire, rc OK. */
    {
        struct curl_slist *grown = curl_slist_append(list, "Expect:");
        if (grown == NULL) {
            *failed = 1;
            return list;
        }
        list = grown;
    }
    if (headers == NULL || starkcore_headers_get(headers, "Content-Type") == NULL) {
        struct curl_slist *grown = curl_slist_append(list, "Content-Type: application/json");
        if (grown == NULL) {
            *failed = 1;
            return list;
        }
        list = grown;
    }
    return list;
}

int STARKCORE_CALL starkcore_transport_curl(void *context, int method, const char *url,
                                            const starkcore_headers *headers, const char *body,
                                            size_t body_len, int timeout_seconds,
                                            starkcore_response **out)
{
    CURL *curl;
    struct curl_slist *list;
    Body received = {NULL, 0, 0};
    starkcore_headers *receivedHeaders = NULL;
    long status = 0;
    CURLcode code;
    int failed = 0;
    int result;

    (void)context;
    if (url == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    *out = NULL;
    if (starkcore_headers_new(&receivedHeaders) != STARKCORE_OK) {
        return STARKCORE_ERROR_MEMORY;
    }
    curl = curl_easy_init();
    if (curl == NULL) {
        starkcore_headers_free(receivedHeaders);
        return STARKCORE_ERROR_TRANSPORT;
    }
    list = buildHeaderList(headers, &failed);
    if (failed) {
        curl_slist_free_all(list);
        curl_easy_cleanup(curl);
        starkcore_headers_free(receivedHeaders);
        return STARKCORE_ERROR_MEMORY;
    }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, methodName(method));
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, list);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, (long)timeout_seconds);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, appendBody);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &received);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, appendHeader);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, receivedHeaders);
    /* the bytes that were signed go out verbatim, whatever the method */
    if (body != NULL && body_len > 0) {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)body_len);
    }

    code = curl_easy_perform(curl);
    if (code == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    }
    curl_slist_free_all(list);
    curl_easy_cleanup(curl);

    if (code != CURLE_OK || received.failed) {
        free(received.data);
        starkcore_headers_free(receivedHeaders);
        return STARKCORE_ERROR_TRANSPORT;
    }
    result = starkcore_response_new((int)status, received.data, received.length, receivedHeaders, out);
    free(received.data);
    starkcore_headers_free(receivedHeaders);
    return result;
}
