/*
 * request.py: the client that holds what relay.py injects, URL assembly, the
 * fixed headers, and the status-to-error mapping of fetch's raiseException
 * path. Sending is delegated to the host's transport.
 */

#include <stdlib.h>
#include <string.h>
#include "../internal.h"

/* ------------------------------------------------------------------ client */

int starkcore_client_new(int host, const char *sdk_version, const starkcore_user *user, starkcore_client **out)
{
    starkcore_client *client;

    if (out == NULL || sdk_version == NULL || starkcore_host_service(host) == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    client = (starkcore_client *)calloc(1, sizeof(*client));
    if (client == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    client->host = host;
    client->user = user;
    client->sdkVersion = starkcoreStrdup(sdk_version);
    client->apiVersion = starkcoreStrdup("v2");
    client->language = STARKCORE_LANGUAGE_EN_US;
    client->timeout = 15;
    client->accessTimeStyle = STARKCORE_ACCESS_TIME_FRACTIONAL;
    client->cache = (StarkcoreCache *)calloc(1, sizeof(*client->cache));
    if (client->sdkVersion == NULL || client->apiVersion == NULL || client->cache == NULL) {
        starkcore_client_free(client);
        return STARKCORE_ERROR_MEMORY;
    }
    /* Before the client is reachable by any other thread. */
    if (starkcoreLockInit(&client->cache->lock) != STARKCORE_OK) {
        starkcore_client_free(client);
        return STARKCORE_ERROR_INTERNAL;
    }
    *out = client;
    return STARKCORE_OK;
}

int starkcore_client_set_transport(starkcore_client *client, starkcore_transport_fn transport, void *context)
{
    if (client == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    client->transport = transport;
    client->transportContext = context;
    return STARKCORE_OK;
}

int starkcore_client_set_api_version(starkcore_client *client, const char *api_version)
{
    char *copy;
    if (client == NULL || api_version == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    copy = starkcoreStrdup(api_version);
    if (copy == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    free(client->apiVersion);
    client->apiVersion = copy;
    return STARKCORE_OK;
}

int starkcore_client_set_language(starkcore_client *client, int language)
{
    if (client == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (starkcore_language_to_string(language) == NULL) {
        return STARKCORE_ERROR_LANGUAGE;
    }
    client->language = language;
    return STARKCORE_OK;
}

int starkcore_client_set_timeout(starkcore_client *client, int seconds)
{
    if (client == NULL || seconds < 0) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    client->timeout = seconds;
    return STARKCORE_OK;
}

int starkcore_client_set_user_agent_prefix(starkcore_client *client, const char *prefix)
{
    char *copy = NULL;
    if (client == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (prefix != NULL && prefix[0] != '\0') {
        copy = starkcoreStrdup(prefix);
        if (copy == NULL) {
            return STARKCORE_ERROR_MEMORY;
        }
    }
    free(client->prefix);
    client->prefix = copy;
    return STARKCORE_OK;
}

int starkcore_client_set_access_time_style(starkcore_client *client, int style)
{
    if (client == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (style != STARKCORE_ACCESS_TIME_FRACTIONAL && style != STARKCORE_ACCESS_TIME_SECONDS) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    client->accessTimeStyle = style;
    return STARKCORE_OK;
}

int starkcore_client_set_max_response_size(starkcore_client *client, size_t bytes)
{
    if (client == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    client->maxResponseSize = bytes;
    return STARKCORE_OK;
}

int starkcore_client_set_user(starkcore_client *client, const starkcore_user *user)
{
    if (client == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    client->user = user;
    return STARKCORE_OK;
}

void starkcore_client_free(starkcore_client *client)
{
    if (client == NULL) {
        return;
    }
    free(client->sdkVersion);
    free(client->apiVersion);
    free(client->prefix);
    if (client->cache != NULL) {
        starkcoreFreePems(client->cache->publicKeyPems, client->cache->publicKeyCount);
    }
    free(client->cache);
    free(client);
}

/* ---------------------------------------------------------------- request */

static int buildUrl(const starkcore_client *client, const char *path, const starkcore_json *query, char **out)
{
    char *buffer = NULL;
    size_t length = 0;
    size_t capacity = 0;
    char *encodedQuery = NULL;
    const char *service = starkcore_host_service(client->host);
    int status;

    status = starkcoreAppendString(&buffer, &length, &capacity,
        client->user->environment == STARKCORE_ENVIRONMENT_PRODUCTION ? "https://api." : "https://sandbox.api.");
    if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &length, &capacity, service); }
    if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &length, &capacity, ".com/"); }
    if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &length, &capacity, client->apiVersion); }
    /* "{base_url}/{path}{query}", request.py:40 - no slash normalization */
    if (status == STARKCORE_OK) { status = starkcoreAppend(&buffer, &length, &capacity, "/", 1); }
    if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &length, &capacity, path); }
    if (status == STARKCORE_OK) { status = starkcore_url_encode(query, &encodedQuery); }
    if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &length, &capacity, encodedQuery); }
    free(encodedQuery);
    if (status != STARKCORE_OK) {
        free(buffer);
        return status;
    }
    *out = buffer;
    return STARKCORE_OK;
}

/* "{prefix-}C-SDK-{host}-{sdk_version}", the shape core-go uses with its language token */
static int buildUserAgent(const starkcore_client *client, const char *prefix, char **out)
{
    char *buffer = NULL;
    size_t length = 0;
    size_t capacity = 0;
    const char *effective = prefix != NULL && prefix[0] != '\0' ? prefix : client->prefix;
    int status = STARKCORE_OK;

    if (effective != NULL && effective[0] != '\0') {
        status = starkcoreAppendString(&buffer, &length, &capacity, effective);
        if (status == STARKCORE_OK) { status = starkcoreAppend(&buffer, &length, &capacity, "-", 1); }
    }
    if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &length, &capacity, "C-SDK-"); }
    if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &length, &capacity, starkcore_host_name(client->host)); }
    if (status == STARKCORE_OK) { status = starkcoreAppend(&buffer, &length, &capacity, "-", 1); }
    if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &length, &capacity, client->sdkVersion); }
    if (status != STARKCORE_OK) {
        free(buffer);
        return status;
    }
    *out = buffer;
    return STARKCORE_OK;
}

int starkcore_request_build(const starkcore_client *client, int method, const char *path, const char *body, size_t body_len,
                            const starkcore_json *query, const char *prefix, starkcore_request **out)
{
    starkcore_request *request;
    starkcore_headers *auth = NULL;
    char *userAgent = NULL;
    int status;
    int index;

    if (client == NULL || path == NULL || out == NULL || (body == NULL && body_len > 0)) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (method < STARKCORE_METHOD_GET || method > STARKCORE_METHOD_DELETE) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    /* checks.check_user */
    if (client->user == NULL) {
        return STARKCORE_ERROR_USER;
    }
    request = (starkcore_request *)calloc(1, sizeof(*request));
    if (request == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    request->method = method;
    request->body = starkcoreStrndup(body == NULL ? "" : body, body_len);
    request->bodyLength = body_len;
    if (request->body == NULL) {
        starkcore_request_free(request);
        return STARKCORE_ERROR_MEMORY;
    }
    status = buildUrl(client, path, query, &request->url);
    if (status == STARKCORE_OK) { status = starkcore_headers_new(&request->headers); }
    if (status == STARKCORE_OK) { status = buildUserAgent(client, prefix, &userAgent); }
    if (status == STARKCORE_OK) { status = starkcore_headers_set(request->headers, "User-Agent", userAgent); }
    if (status == STARKCORE_OK) { status = starkcore_headers_set(request->headers, "Accept-Language", starkcore_language_to_string(client->language)); }
    if (status == STARKCORE_OK) { status = starkcore_headers_set(request->headers, "Content-Type", "application/json"); }
    if (status == STARKCORE_OK) { status = starkcore_auth_headers(client->user, client->accessTimeStyle, request->body, request->bodyLength, &auth); }
    for (index = 0; status == STARKCORE_OK && index < starkcore_headers_count(auth); index++) {
        status = starkcore_headers_set(request->headers, starkcore_headers_name_at(auth, index), starkcore_headers_value_at(auth, index));
    }
    starkcore_headers_free(auth);
    free(userAgent);
    if (status != STARKCORE_OK) {
        starkcore_request_free(request);
        return status;
    }
    *out = request;
    return STARKCORE_OK;
}

int starkcore_request_build_json(const starkcore_client *client, int method, const char *path, const starkcore_json *payload,
                                 const starkcore_json *query, const char *prefix, starkcore_request **out)
{
    char *body = NULL;
    size_t bodyLength = 0;
    int status;

    /* dumps(payload) if payload else "" */
    if (payload != NULL && !starkcoreJsonIsFalsy(payload)) {
        status = starkcore_json_print(payload, &body, &bodyLength);
        if (status != STARKCORE_OK) {
            return status;
        }
    }
    status = starkcore_request_build(client, method, path, body == NULL ? "" : body, bodyLength, query, prefix, out);
    free(body);
    return status;
}

int starkcore_request_method(const starkcore_request *request)
{
    return request == NULL ? STARKCORE_ERROR_ARGUMENT : request->method;
}

const char *starkcore_request_url(const starkcore_request *request)
{
    return request == NULL ? NULL : request->url;
}

const starkcore_headers *starkcore_request_headers(const starkcore_request *request)
{
    return request == NULL ? NULL : request->headers;
}

const char *starkcore_request_body(const starkcore_request *request, size_t *out_len)
{
    if (request == NULL) {
        return NULL;
    }
    if (out_len != NULL) {
        *out_len = request->bodyLength;
    }
    return request->body;
}

int starkcore_request_send(const starkcore_client *client, const starkcore_request *request, starkcore_response **out)
{
    starkcore_response *response = NULL;
    int status;

    if (client == NULL || request == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (client->transport == NULL) {
        return STARKCORE_ERROR_NO_TRANSPORT;
    }
    if (out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    status = client->transport(client->transportContext, request->method, request->url, request->headers,
                               request->body, request->bodyLength, client->timeout, &response);
    /* fetch's bare except: a transport failure becomes Response(status=0, content=error) */
    if (status != STARKCORE_OK || response == NULL) {
        const char *text = starkcore_strerror(STARKCORE_ERROR_TRANSPORT);
        starkcore_response_free(response);
        response = NULL;
        status = starkcore_response_new(0, (const unsigned char *)text, strlen(text), NULL, &response);
        if (status != STARKCORE_OK) {
            return status;
        }
    }
    if (client->maxResponseSize > 0 && response->contentLength > client->maxResponseSize) {
        starkcore_response_free(response);
        return STARKCORE_ERROR_SIZE;
    }
    *out = response;
    return STARKCORE_OK;
}

void starkcore_request_free(starkcore_request *request)
{
    if (request == NULL) {
        return;
    }
    free(request->url);
    free(request->body);
    starkcore_headers_free(request->headers);
    free(request);
}

int starkcore_fetch(const starkcore_client *client, int method, const char *path, const starkcore_json *payload,
                    const starkcore_json *query, const char *prefix, starkcore_response **out)
{
    starkcore_request *request = NULL;
    int status = starkcore_request_build_json(client, method, path, payload, query, prefix, &request);
    if (status != STARKCORE_OK) {
        return status;
    }
    status = starkcore_request_send(client, request, out);
    starkcore_request_free(request);
    return status;
}

int starkcoreFetch(const starkcore_client *client, int method, const char *path, const starkcore_json *payload,
                   const starkcore_json *query, const char *prefix, starkcore_response **out)
{
    return starkcore_fetch(client, method, path, payload, query, prefix, out);
}

/* --------------------------------------------------------------- response */

int starkcore_response_new(int status, const unsigned char *content, size_t content_len, const starkcore_headers *headers,
                           starkcore_response **out)
{
    starkcore_response *response;

    if (out == NULL || (content == NULL && content_len > 0)) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    response = (starkcore_response *)calloc(1, sizeof(*response));
    if (response == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    response->status = status;
    response->content = (unsigned char *)malloc(content_len + 1);
    if (response->content == NULL) {
        free(response);
        return STARKCORE_ERROR_MEMORY;
    }
    if (content_len > 0) {
        memcpy(response->content, content, content_len);
    }
    response->content[content_len] = '\0';
    response->contentLength = content_len;
    if (headers != NULL && starkcoreHeadersClone(headers, &response->headers) != STARKCORE_OK) {
        starkcore_response_free(response);
        return STARKCORE_ERROR_MEMORY;
    }
    *out = response;
    return STARKCORE_OK;
}

int starkcore_response_status(const starkcore_response *response)
{
    return response == NULL ? STARKCORE_ERROR_ARGUMENT : response->status;
}

const unsigned char *starkcore_response_content(const starkcore_response *response, size_t *out_len)
{
    if (response == NULL) {
        return NULL;
    }
    if (out_len != NULL) {
        *out_len = response->contentLength;
    }
    return response->content;
}

const char *starkcore_response_header(const starkcore_response *response, const char *name)
{
    return response == NULL ? NULL : starkcore_headers_get(response->headers, name);
}

int starkcore_response_json(const starkcore_response *response, starkcore_json **out)
{
    if (response == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    return starkcore_json_parse((const char *)response->content, response->contentLength, out);
}

int starkcore_response_check(const starkcore_response *response, starkcore_errors **out_errors)
{
    if (response == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (out_errors != NULL) {
        *out_errors = NULL;
    }
    if (response->status == 500) {
        return STARKCORE_ERROR_INTERNAL_SERVER;
    }
    if (response->status == 400) {
        /* InputErrors(response.json()["errors"]) with no try/except around it */
        starkcore_json *json = NULL;
        const cJSON *errors;
        starkcore_errors *parsed = NULL;
        int status = starkcore_response_json(response, &json);
        if (status != STARKCORE_OK) {
            return STARKCORE_ERROR_ENCODING;
        }
        errors = cJSON_GetObjectItemCaseSensitive(STARKCORE_TO_CJSON(json), "errors");
        if (errors == NULL) {
            starkcore_json_free(json);
            return STARKCORE_ERROR_MISSING_KEY;
        }
        status = starkcoreErrorsFromJson(errors, &parsed);
        starkcore_json_free(json);
        if (status != STARKCORE_OK) {
            return status;
        }
        if (out_errors != NULL) {
            *out_errors = parsed;
        } else {
            starkcore_errors_free(parsed);
        }
        return STARKCORE_ERROR_INPUT;
    }
    if (response->status != 200) {
        return STARKCORE_ERROR_UNKNOWN;
    }
    return STARKCORE_OK;
}

void starkcore_response_free(starkcore_response *response)
{
    if (response == NULL) {
        return;
    }
    free(response->content);
    starkcore_headers_free(response->headers);
    free(response);
}
