/*
 * parse.py: inbound webhook and event verification.
 *
 *   verify(content, signature):
 *     signature = Signature.fromBase64(signature)  -> InvalidSignatureError on failure
 *     keys = [cached newest key] or GET /public-key?limit=10 -> every json["publicKeys"][i]["content"]
 *     if valid(content, any key): return
 *     keys = fetched again, newest key cached
 *     if valid(content, any key): return
 *     raise InvalidSignatureError
 *
 *   valid(content): verify as received; else verify dumps(loads(content), sort_keys=True)
 */

#include <stdlib.h>
#include <string.h>
#include "../internal.h"

void starkcoreFreePems(char **pems, size_t count)
{
    size_t index;

    if (pems == NULL) {
        return;
    }
    for (index = 0; index < count; index++) {
        free(pems[index]);
    }
    free(pems);
}

static int fetchPublicKeys(const starkcore_client *client, char ***out, size_t *outCount, starkcore_errors **errors)
{
    starkcore_json *query = NULL;
    starkcore_json *json = NULL;
    const cJSON *keys;
    const cJSON *key;
    const cJSON *content;
    char **pems;
    size_t count = 0;
    int status;

    status = starkcore_json_new_object(&query);
    if (status == STARKCORE_OK) { status = starkcore_json_set_number(query, "limit", 10); }
    /* path "/public-key", so the URL carries python's "/v2//public-key" (parse.py:72) */
    if (status == STARKCORE_OK) { status = starkcoreFetchJson(client, STARKCORE_METHOD_GET, "/public-key", NULL, query, &json, errors); }
    starkcore_json_free(query);
    if (status != STARKCORE_OK) {
        return status;
    }
    keys = cJSON_GetObjectItemCaseSensitive(STARKCORE_TO_CJSON(json), "publicKeys");
    if (!cJSON_IsArray(keys)) {
        starkcore_json_free(json);
        return STARKCORE_ERROR_MISSING_KEY;
    }
    pems = (char **)calloc((size_t)cJSON_GetArraySize(keys) + 1, sizeof(*pems));
    if (pems == NULL) {
        starkcore_json_free(json);
        return STARKCORE_ERROR_MEMORY;
    }
    cJSON_ArrayForEach(key, keys) {
        content = cJSON_GetObjectItemCaseSensitive(key, "content");
        if (!cJSON_IsString(content)) {
            starkcoreFreePems(pems, count);
            starkcore_json_free(json);
            return STARKCORE_ERROR_MISSING_KEY;
        }
        pems[count] = starkcoreStrdup(content->valuestring);
        if (pems[count] == NULL) {
            starkcoreFreePems(pems, count);
            starkcore_json_free(json);
            return STARKCORE_ERROR_MEMORY;
        }
        count++;
    }
    starkcore_json_free(json);
    *out = pems;
    *outCount = count;
    return STARKCORE_OK;
}

/* Copy the cached PEM out under the lock. No borrowed pointer escapes it, so a
   concurrent refresh can free the slot the moment we release. */
static char *copyCached(const starkcore_client *client, int *present)
{
    char *copy = NULL;
    starkcoreLockAcquire(&client->cache->lock);
    *present = client->cache->publicKeyPem != NULL;
    if (*present) {
        copy = starkcoreStrdup(client->cache->publicKeyPem);
    }
    starkcoreLockRelease(&client->cache->lock);
    return copy;
}

/* The cached key as a one-element list the caller owns. */
static int cachedList(const starkcore_client *client, int *present, char ***out)
{
    char *cached = copyCached(client, present);
    char **pems;

    if (!*present) {
        return STARKCORE_OK;
    }
    if (cached == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    pems = (char **)calloc(1, sizeof(*pems));
    if (pems == NULL) {
        free(cached);
        return STARKCORE_ERROR_MEMORY;
    }
    pems[0] = cached;
    *out = pems;
    return STARKCORE_OK;
}

/* Only the newest key is cached: an older key is trusted only while a fresh
   /public-key still lists it. Installed under the lock, since the free of the
   previous value is what raced with copyCached. */
static int cacheNewest(const starkcore_client *client, const char *pem)
{
    char *copy = starkcoreStrdup(pem);

    if (copy == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    starkcoreLockAcquire(&client->cache->lock);
    free(client->cache->publicKeyPem);
    client->cache->publicKeyPem = copy;
    starkcoreLockRelease(&client->cache->lock);
    return STARKCORE_OK;
}

int starkcore_parse_public_keys(const starkcore_client *client, int refresh, char ***out_pems, size_t *out_count,
                                starkcore_errors **errors)
{
    char **pems = NULL;
    size_t count = 0;
    int present = 0;
    int status;

    if (client == NULL || out_pems == NULL || out_count == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (errors != NULL) {
        *errors = NULL;
    }
    status = refresh ? STARKCORE_OK : cachedList(client, &present, &pems);
    if (present && status != STARKCORE_OK) {
        return status;
    }
    if (present) {
        *out_pems = pems;
        *out_count = 1;
        return STARKCORE_OK;
    }
    status = fetchPublicKeys(client, &pems, &count, errors);
    if (status != STARKCORE_OK) {
        return status;
    }
    status = count == 0 ? STARKCORE_OK : cacheNewest(client, pems[0]);
    if (status != STARKCORE_OK) {
        starkcoreFreePems(pems, count);
        return status;
    }
    *out_pems = pems;
    *out_count = count;
    return STARKCORE_OK;
}

void starkcore_parse_public_keys_free(char **pems, size_t count)
{
    starkcoreFreePems(pems, count);
}

int starkcore_parse_public_key(const starkcore_client *client, int refresh, char **out_pem, starkcore_errors **errors)
{
    char **pems = NULL;
    size_t count = 0;
    int status;

    if (client == NULL || out_pem == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    *out_pem = NULL;
    status = starkcore_parse_public_keys(client, refresh, &pems, &count, errors);
    if (status != STARKCORE_OK) {
        return status;
    }
    if (count == 0) {
        starkcoreFreePems(pems, count);
        return STARKCORE_ERROR_MISSING_KEY;
    }
    *out_pem = pems[0];
    pems[0] = NULL;
    starkcoreFreePems(pems, count);
    return STARKCORE_OK;
}

static int anyVerifies(char *const *pems, size_t count, const char *text, size_t textLength, const char *signature)
{
    size_t index;

    for (index = 0; index < count; index++) {
        if (starkcore_auth_verify(pems[index], text, textLength, signature) == STARKCORE_OK) {
            return 1;
        }
    }
    return 0;
}

/* _is_signature_valid for every key: the content as received, else
   dumps(loads(content), sort_keys=True), normalized once for all keys. */
static int anyValid(char *const *pems, size_t count, const char *content, size_t contentLength, const char *signature)
{
    char *normalized = NULL;
    size_t normalizedLength = 0;
    int valid;

    if (anyVerifies(pems, count, content, contentLength, signature)) {
        return 1;
    }
    if (starkcoreJsonPythonDumpsSorted(content, contentLength, &normalized, &normalizedLength) != STARKCORE_OK) {
        return 0;
    }
    valid = anyVerifies(pems, count, normalized, normalizedLength, signature);
    free(normalized);
    return valid;
}

int starkcore_parse_verify(const starkcore_client *client, const char *content, size_t content_len,
                           const char *signature_base64, starkcore_errors **errors)
{
    starkecdsa_signature *parsed = NULL;
    char **pems = NULL;
    size_t count = 0;
    int valid;
    int status;

    if (client == NULL || content == NULL || signature_base64 == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (errors != NULL) {
        *errors = NULL;
    }
    /* Signature.fromBase64 fails before any key is fetched */
    if (starkecdsa_signature_from_base64(signature_base64, 0, &parsed) != STARKECDSA_OK) {
        return STARKCORE_ERROR_SIGNATURE;
    }
    starkecdsa_signature_free(parsed);

    status = starkcore_parse_public_keys(client, 0, &pems, &count, errors);
    if (status != STARKCORE_OK) {
        return status;
    }
    valid = anyValid(pems, count, content, content_len, signature_base64);
    starkcoreFreePems(pems, count);
    if (valid) {
        return STARKCORE_OK;
    }

    status = starkcore_parse_public_keys(client, 1, &pems, &count, errors);
    if (status != STARKCORE_OK) {
        return status;
    }
    valid = anyValid(pems, count, content, content_len, signature_base64);
    starkcoreFreePems(pems, count);
    return valid ? STARKCORE_OK : STARKCORE_ERROR_SIGNATURE;
}

int starkcore_parse_and_verify(const starkcore_client *client, const char *content, size_t content_len,
                               const char *signature_base64, const char *key, starkcore_json **out, starkcore_errors **errors)
{
    starkcore_json *json = NULL;
    int status;

    if (out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    status = starkcore_parse_verify(client, content, content_len, signature_base64, errors);
    if (status != STARKCORE_OK) {
        return status;
    }
    status = starkcore_json_parse(content, content_len, &json);
    if (status != STARKCORE_OK) {
        return status;
    }
    if (key == NULL) {
        *out = json;
        return STARKCORE_OK;
    }
    {
        cJSON *member = cJSON_DetachItemFromObjectCaseSensitive(STARKCORE_TO_CJSON(json), key);
        starkcore_json_free(json);
        if (member == NULL) {
            return STARKCORE_ERROR_MISSING_KEY;
        }
        *out = STARKCORE_FROM_CJSON(member);
    }
    return STARKCORE_OK;
}
