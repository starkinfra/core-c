/*
 * parse.py: inbound webhook and event verification.
 *
 *   verify(content, signature):
 *     signature = Signature.fromBase64(signature)  -> InvalidSignatureError on failure
 *     cached key valid(content)?  -> return
 *     GET /public-key?limit=10: valid(content) against ANY listed key -> return
 *     the first usable (newest) listed key becomes the cache; none usable drops it
 *     a response without a publicKeys list is an error, not InvalidSignatureError
 *     raise InvalidSignatureError
 *
 *   valid(content): verify as received; else verify dumps(loads(content), sort_keys=True)
 */

#include <stdlib.h>
#include <string.h>
#include "../internal.h"

static int fetchPublicKey(const starkcore_client *client, char **out, starkcore_errors **errors)
{
    starkcore_json *query = NULL;
    starkcore_json *json = NULL;
    const cJSON *keys;
    const cJSON *first;
    const cJSON *content;
    int status;

    status = starkcore_json_new_object(&query);
    if (status == STARKCORE_OK) { status = starkcore_json_set_number(query, "limit", 1); }
    /* path "/public-key", so the URL carries python's "/v2//public-key" (parse.py:72) */
    if (status == STARKCORE_OK) { status = starkcoreFetchJson(client, STARKCORE_METHOD_GET, "/public-key", NULL, query, &json, errors); }
    starkcore_json_free(query);
    if (status != STARKCORE_OK) {
        return status;
    }
    keys = cJSON_GetObjectItemCaseSensitive(STARKCORE_TO_CJSON(json), "publicKeys");
    first = cJSON_IsArray(keys) ? cJSON_GetArrayItem(keys, 0) : NULL;
    content = first == NULL ? NULL : cJSON_GetObjectItemCaseSensitive(first, "content");
    if (!cJSON_IsString(content)) {
        starkcore_json_free(json);
        return STARKCORE_ERROR_MISSING_KEY;
    }
    *out = starkcoreStrdup(content->valuestring);
    starkcore_json_free(json);
    return *out == NULL ? STARKCORE_ERROR_MEMORY : STARKCORE_OK;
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

/* A key the list no longer carries must stop being trusted. */
static void clearCached(const starkcore_client *client)
{
    starkcoreLockAcquire(&client->cache->lock);
    free(client->cache->publicKeyPem);
    client->cache->publicKeyPem = NULL;
    starkcoreLockRelease(&client->cache->lock);
}

/* Install a freshly fetched PEM and hand back a private copy, both under the
   lock: the free of the previous value is what raced with copyCached. */
static char *replaceCached(const starkcore_client *client, char *pem)
{
    char *copy;
    starkcoreLockAcquire(&client->cache->lock);
    free(client->cache->publicKeyPem);
    client->cache->publicKeyPem = pem;
    copy = starkcoreStrdup(pem);
    starkcoreLockRelease(&client->cache->lock);
    return copy;
}

int starkcore_parse_public_key(const starkcore_client *client, int refresh, char **out_pem, starkcore_errors **errors)
{
    char *pem = NULL;
    int present = 0;
    int status;

    if (client == NULL || out_pem == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (errors != NULL) {
        *errors = NULL;
    }
    if (!refresh) {
        *out_pem = copyCached(client, &present);
        if (present) {
            return *out_pem == NULL ? STARKCORE_ERROR_MEMORY : STARKCORE_OK;
        }
    }
    status = fetchPublicKey(client, &pem, errors);
    if (status != STARKCORE_OK) {
        return status;
    }
    *out_pem = replaceCached(client, pem);
    return *out_pem == NULL ? STARKCORE_ERROR_MEMORY : STARKCORE_OK;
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

/* The listed keys are external: one that does not parse is skipped, not fatal. */
static int isUsable(const char *pem)
{
    starkecdsa_public_key *key = NULL;

    if (starkecdsa_public_key_from_pem(pem, &key) != STARKECDSA_OK) {
        return 0;
    }
    starkecdsa_public_key_free(key);
    return 1;
}

static int fetchPublicKeys(const starkcore_client *client, starkcore_json **out, starkcore_errors **errors)
{
    starkcore_json *query = NULL;
    int status;

    status = starkcore_json_new_object(&query);
    if (status == STARKCORE_OK) { status = starkcore_json_set_number(query, "limit", 10); }
    if (status == STARKCORE_OK) { status = starkcoreFetchJson(client, STARKCORE_METHOD_GET, "/public-key", NULL, query, out, errors); }
    starkcore_json_free(query);
    return status;
}

/* Caches the first usable (newest) key and stops at the first one that verifies. */
static int verifyAgainstListed(const starkcore_client *client, const cJSON *keys, const char *content, size_t contentLength,
                               const char *signature, int *matched)
{
    const cJSON *listed;
    int isFirstUsable = 1;

    *matched = 0;
    cJSON_ArrayForEach(listed, keys) {
        const cJSON *pem = cJSON_IsObject(listed) ? cJSON_GetObjectItemCaseSensitive(listed, "content") : NULL;
        if (!cJSON_IsString(pem) || !isUsable(pem->valuestring)) {
            continue;
        }
        if (isFirstUsable) {
            char *copy = starkcoreStrdup(pem->valuestring);
            if (copy == NULL) {
                clearCached(client);
                return STARKCORE_ERROR_MEMORY;
            }
            free(replaceCached(client, copy));
            isFirstUsable = 0;
        }
        if (isValid(pem->valuestring, content, contentLength, signature)) {
            *matched = 1;
            return STARKCORE_OK;
        }
    }
    if (isFirstUsable) {
        clearCached(client);
    }
    return STARKCORE_OK;
}

int starkcore_parse_verify(const starkcore_client *client, const char *content, size_t content_len,
                           const char *signature_base64, starkcore_errors **errors)
{
    starkecdsa_signature *parsed = NULL;
    starkcore_json *json = NULL;
    const cJSON *keys;
    char *pem = NULL;
    int present = 0;
    int matched = 0;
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

    pem = copyCached(client, &present);
    if (present && pem == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    matched = present && isValid(pem, content, content_len, signature_base64);
    free(pem);
    if (matched) {
        return STARKCORE_OK;
    }

    status = fetchPublicKeys(client, &json, errors);
    if (status != STARKCORE_OK) {
        return status;
    }
    keys = cJSON_GetObjectItemCaseSensitive(STARKCORE_TO_CJSON(json), "publicKeys");
    if (!cJSON_IsArray(keys)) {
        starkcore_json_free(json);
        return STARKCORE_ERROR_MISSING_KEY;
    }
    status = verifyAgainstListed(client, keys, content, content_len, signature_base64, &matched);
    starkcore_json_free(json);
    if (status != STARKCORE_OK) {
        return status;
    }
    return matched ? STARKCORE_OK : STARKCORE_ERROR_SIGNATURE;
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
