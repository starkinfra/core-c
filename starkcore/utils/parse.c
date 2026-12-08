/*
 * parse.py: inbound webhook and event verification.
 *
 *   verify(content, signature):
 *     signature = Signature.fromBase64(signature)  -> InvalidSignatureError on failure
 *     keys = cached or GET /public-key?limit=10 -> every json["publicKeys"][i]["content"]
 *     if valid(content, any key): return
 *     keys = fetched again, cache refreshed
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

/* Deep copy, so no borrowed pointer into the cache ever leaves the lock. */
static int copyPems(char *const *pems, size_t count, char ***out)
{
    char **copy = (char **)calloc(count == 0 ? 1 : count, sizeof(*copy));
    size_t index;

    if (copy == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    for (index = 0; index < count; index++) {
        copy[index] = starkcoreStrdup(pems[index]);
        if (copy[index] == NULL) {
            starkcoreFreePems(copy, count);
            return STARKCORE_ERROR_MEMORY;
        }
    }
    *out = copy;
    return STARKCORE_OK;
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

/* Copy the cached list out under the lock. No borrowed pointer escapes it, so a
   concurrent refresh can free the slots the moment we release. */
static int copyCached(const starkcore_client *client, int *present, char ***out, size_t *outCount)
{
    int status = STARKCORE_OK;

    starkcoreLockAcquire(&client->cache->lock);
    *present = client->cache->hasPublicKeys;
    if (*present) {
        status = copyPems(client->cache->publicKeyPems, client->cache->publicKeyCount, out);
        *outCount = client->cache->publicKeyCount;
    }
    starkcoreLockRelease(&client->cache->lock);
    return status;
}

/* Install a freshly fetched list and hand back a private copy, both under the
   lock: the free of the previous list is what raced with copyCached. The cache
   takes ownership of pems. */
static int replaceCached(const starkcore_client *client, char **pems, size_t count, char ***out)
{
    int status;

    starkcoreLockAcquire(&client->cache->lock);
    starkcoreFreePems(client->cache->publicKeyPems, client->cache->publicKeyCount);
    client->cache->publicKeyPems = pems;
    client->cache->publicKeyCount = count;
    client->cache->hasPublicKeys = 1;
    status = copyPems(pems, count, out);
    starkcoreLockRelease(&client->cache->lock);
    return status;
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
    if (!refresh) {
        status = copyCached(client, &present, out_pems, out_count);
        if (present) {
            return status;
        }
    }
    status = fetchPublicKeys(client, &pems, &count, errors);
    if (status != STARKCORE_OK) {
        return status;
    }
    status = replaceCached(client, pems, count, out_pems);
    *out_count = count;
    return status;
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

/* _is_signature_valid */
static int isValid(const char *pem, const char *content, size_t contentLength, const char *signature)
{
    char *normalized = NULL;
    size_t normalizedLength = 0;
    int status;

    if (starkcore_auth_verify(pem, content, contentLength, signature) == STARKCORE_OK) {
        return 1;
    }
    if (starkcoreJsonPythonDumpsSorted(content, contentLength, &normalized, &normalizedLength) != STARKCORE_OK) {
        return 0;
    }
    status = starkcore_auth_verify(pem, normalized, normalizedLength, signature);
    free(normalized);
    return status == STARKCORE_OK;
}

static int anyValid(char *const *pems, size_t count, const char *content, size_t contentLength, const char *signature)
{
    size_t index;

    for (index = 0; index < count; index++) {
        if (isValid(pems[index], content, contentLength, signature)) {
            return 1;
        }
    }
    return 0;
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
