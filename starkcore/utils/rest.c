/*
 * rest.py: one function per REST shape. Each builds the path from the
 * resource name, sends, maps the status, and unwraps the envelope key. The
 * hydration python does with from_api_json is sdk-c's job, so JSON comes back.
 */

#include <stdlib.h>
#include <string.h>
#include "../internal.h"

int starkcoreFetchJson(const starkcore_client *client, int method, const char *path, const starkcore_json *payload,
                       const starkcore_json *query, starkcore_json **out, starkcore_errors **errors)
{
    starkcore_response *response = NULL;
    int status;

    if (errors != NULL) {
        *errors = NULL;
    }
    status = starkcoreFetch(client, method, path, payload, query, NULL, &response);
    if (status != STARKCORE_OK) {
        return status;
    }
    status = starkcore_response_check(response, errors);
    if (status != STARKCORE_OK) {
        starkcore_response_free(response);
        return status;
    }
    status = starkcore_response_json(response, out);
    starkcore_response_free(response);
    return status;
}

/* json[key]: detach the member and drop the envelope; KeyError is MISSING_KEY */
static int unwrap(starkcore_json *envelope, const char *key, starkcore_json **out)
{
    cJSON *member = cJSON_DetachItemFromObjectCaseSensitive(STARKCORE_TO_CJSON(envelope), key);
    starkcore_json_free(envelope);
    if (member == NULL) {
        return STARKCORE_ERROR_MISSING_KEY;
    }
    *out = STARKCORE_FROM_CJSON(member);
    return STARKCORE_OK;
}

static int joinPath(const char *endpoint, const char *id, const char *sub, char **out)
{
    char *buffer = NULL;
    size_t length = 0;
    size_t capacity = 0;
    int status = starkcoreAppendString(&buffer, &length, &capacity, endpoint);
    if (status == STARKCORE_OK && id != NULL) {
        status = starkcoreAppend(&buffer, &length, &capacity, "/", 1);
        if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &length, &capacity, id); }
    }
    if (status == STARKCORE_OK && sub != NULL) {
        status = starkcoreAppend(&buffer, &length, &capacity, "/", 1);
        if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &length, &capacity, sub); }
    }
    if (status != STARKCORE_OK) {
        free(buffer);
        return status;
    }
    *out = buffer;
    return STARKCORE_OK;
}

typedef struct {
    char *endpoint;
    char *lastName;
    char *lastNamePlural;
} Names;

static int resolveNames(const char *resourceName, Names *names)
{
    int status;
    memset(names, 0, sizeof(*names));
    if (resourceName == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    status = starkcore_api_endpoint(resourceName, &names->endpoint);
    if (status == STARKCORE_OK) { status = starkcore_api_last_name(resourceName, &names->lastName); }
    if (status == STARKCORE_OK) { status = starkcore_api_last_name_plural(resourceName, &names->lastNamePlural); }
    return status;
}

static void freeNames(Names *names)
{
    free(names->endpoint);
    free(names->lastName);
    free(names->lastNamePlural);
}

int starkcore_rest_get_page(const starkcore_client *client, const char *resource_name, const starkcore_json *query,
                            starkcore_json **out_entities, char **out_cursor, starkcore_errors **errors)
{
    Names names;
    starkcore_json *json = NULL;
    const cJSON *cursor;
    int status;

    if (client == NULL || out_entities == NULL || out_cursor == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    *out_cursor = NULL;
    status = resolveNames(resource_name, &names);
    if (status == STARKCORE_OK) { status = starkcoreFetchJson(client, STARKCORE_METHOD_GET, names.endpoint, NULL, query, &json, errors); }
    if (status != STARKCORE_OK) {
        freeNames(&names);
        return status;
    }
    /* json.get("cursor"): None when absent or null */
    cursor = cJSON_GetObjectItemCaseSensitive(STARKCORE_TO_CJSON(json), "cursor");
    if (cJSON_IsString(cursor)) {
        *out_cursor = starkcoreStrdup(cursor->valuestring);
        if (*out_cursor == NULL) {
            starkcore_json_free(json);
            freeNames(&names);
            return STARKCORE_ERROR_MEMORY;
        }
    }
    status = unwrap(json, names.lastNamePlural, out_entities);
    if (status != STARKCORE_OK) {
        free(*out_cursor);
        *out_cursor = NULL;
    }
    freeNames(&names);
    return status;
}

static int getUnwrapped(const starkcore_client *client, const char *resource_name, const char *id, const char *sub,
                        const char *subResourceForKey, int plural, const starkcore_json *query,
                        starkcore_json **out, starkcore_errors **errors)
{
    Names names;
    Names subNames;
    char *path = NULL;
    char *subEndpoint = NULL;
    starkcore_json *json = NULL;
    const char *key;
    int status;

    if (client == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    memset(&subNames, 0, sizeof(subNames));
    status = resolveNames(resource_name, &names);
    if (status == STARKCORE_OK && sub != NULL) {
        status = starkcore_api_endpoint(sub, &subEndpoint);
    }
    if (status == STARKCORE_OK && subResourceForKey != NULL) {
        status = resolveNames(subResourceForKey, &subNames);
    }
    if (status == STARKCORE_OK) { status = joinPath(names.endpoint, id, subEndpoint, &path); }
    if (status == STARKCORE_OK) { status = starkcoreFetchJson(client, STARKCORE_METHOD_GET, path, NULL, query, &json, errors); }
    if (status == STARKCORE_OK) {
        Names *source = subResourceForKey != NULL ? &subNames : &names;
        key = plural ? source->lastNamePlural : source->lastName;
        status = unwrap(json, key, out);
    }
    free(path);
    free(subEndpoint);
    freeNames(&names);
    freeNames(&subNames);
    return status;
}

int starkcore_rest_get_id(const starkcore_client *client, const char *resource_name, const char *id, const starkcore_json *query,
                          starkcore_json **out_entity, starkcore_errors **errors)
{
    if (id == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    return getUnwrapped(client, resource_name, id, NULL, NULL, 0, query, out_entity, errors);
}

int starkcore_rest_get_sub_resource(const starkcore_client *client, const char *resource_name, const char *id,
                                    const char *sub_resource_name, const starkcore_json *query,
                                    starkcore_json **out_entity, starkcore_errors **errors)
{
    if (id == NULL || sub_resource_name == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    return getUnwrapped(client, resource_name, id, sub_resource_name, sub_resource_name, 0, query, out_entity, errors);
}

int starkcore_rest_get_sub_resources(const starkcore_client *client, const char *resource_name, const char *id,
                                     const char *sub_resource_name, const starkcore_json *query,
                                     starkcore_json **out_entities, starkcore_errors **errors)
{
    if (id == NULL || sub_resource_name == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    return getUnwrapped(client, resource_name, id, sub_resource_name, sub_resource_name, 1, query, out_entities, errors);
}

int starkcore_rest_get_content(const starkcore_client *client, const char *resource_name, const char *id,
                               const char *sub_resource_name, const starkcore_json *query,
                               unsigned char **out, size_t *out_len, starkcore_errors **errors)
{
    Names names;
    char *path = NULL;
    starkcore_response *response = NULL;
    int status;

    if (client == NULL || id == NULL || sub_resource_name == NULL || out == NULL || out_len == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (errors != NULL) {
        *errors = NULL;
    }
    status = resolveNames(resource_name, &names);
    if (status == STARKCORE_OK) { status = joinPath(names.endpoint, id, sub_resource_name, &path); }
    if (status == STARKCORE_OK) { status = starkcoreFetch(client, STARKCORE_METHOD_GET, path, NULL, query, NULL, &response); }
    if (status == STARKCORE_OK) { status = starkcore_response_check(response, errors); }
    if (status == STARKCORE_OK) {
        *out = (unsigned char *)malloc(response->contentLength + 1);
        if (*out == NULL) {
            status = STARKCORE_ERROR_MEMORY;
        } else {
            memcpy(*out, response->content, response->contentLength);
            (*out)[response->contentLength] = '\0';
            *out_len = response->contentLength;
        }
    }
    starkcore_response_free(response);
    free(path);
    freeNames(&names);
    return status;
}

/* {plural: [api_json(e) for e in entities]} */
static int wrapEntities(const starkcore_json *entities, const char *plural, starkcore_json **out)
{
    starkcore_json *cast = NULL;
    starkcore_json *payload = NULL;
    int status;

    if (entities == NULL || !cJSON_IsArray(STARKCORE_TO_CONST_CJSON(entities))) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    status = starkcore_api_cast(entities, &cast);
    if (status == STARKCORE_OK) { status = starkcore_json_new_object(&payload); }
    if (status == STARKCORE_OK) { status = starkcore_json_set_json(payload, plural, cast); cast = NULL; }
    if (status != STARKCORE_OK) {
        starkcore_json_free(cast);
        starkcore_json_free(payload);
        return status;
    }
    *out = payload;
    return STARKCORE_OK;
}

static int sendMulti(const starkcore_client *client, int method, const char *resource_name, const starkcore_json *entities,
                     const starkcore_json *query, starkcore_json **out_entities, starkcore_errors **errors)
{
    Names names;
    starkcore_json *payload = NULL;
    starkcore_json *json = NULL;
    int status;

    if (client == NULL || out_entities == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    status = resolveNames(resource_name, &names);
    if (status == STARKCORE_OK) { status = wrapEntities(entities, names.lastNamePlural, &payload); }
    if (status == STARKCORE_OK) { status = starkcoreFetchJson(client, method, names.endpoint, payload, query, &json, errors); }
    if (status == STARKCORE_OK) { status = unwrap(json, names.lastNamePlural, out_entities); }
    starkcore_json_free(payload);
    freeNames(&names);
    return status;
}

int starkcore_rest_post_multi(const starkcore_client *client, const char *resource_name, const starkcore_json *entities,
                              const starkcore_json *query, starkcore_json **out_entities, starkcore_errors **errors)
{
    return sendMulti(client, STARKCORE_METHOD_POST, resource_name, entities, query, out_entities, errors);
}

int starkcore_rest_put_multi(const starkcore_client *client, const char *resource_name, const starkcore_json *entities,
                             const starkcore_json *query, starkcore_json **out_entities, starkcore_errors **errors)
{
    return sendMulti(client, STARKCORE_METHOD_PUT, resource_name, entities, query, out_entities, errors);
}

static int sendSingle(const starkcore_client *client, int method, const char *resource_name, const char *id,
                      const char *sub, const starkcore_json *entity, const starkcore_json *query,
                      starkcore_json **out_entity, starkcore_errors **errors)
{
    Names names;
    Names subNames;
    char *path = NULL;
    char *subEndpoint = NULL;
    starkcore_json *cast = NULL;
    starkcore_json *json = NULL;
    int status;

    if (client == NULL || out_entity == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    memset(&subNames, 0, sizeof(subNames));
    status = resolveNames(resource_name, &names);
    if (status == STARKCORE_OK && sub != NULL) {
        status = resolveNames(sub, &subNames);
        if (status == STARKCORE_OK) { status = starkcore_api_endpoint(sub, &subEndpoint); }
    }
    if (status == STARKCORE_OK) { status = joinPath(names.endpoint, id, subEndpoint, &path); }
    if (status == STARKCORE_OK && entity != NULL) { status = starkcore_api_cast(entity, &cast); }
    if (status == STARKCORE_OK) { status = starkcoreFetchJson(client, method, path, cast, query, &json, errors); }
    if (status == STARKCORE_OK) { status = unwrap(json, sub != NULL ? subNames.lastName : names.lastName, out_entity); }
    starkcore_json_free(cast);
    free(path);
    free(subEndpoint);
    freeNames(&names);
    freeNames(&subNames);
    return status;
}

int starkcore_rest_post_single(const starkcore_client *client, const char *resource_name, const starkcore_json *entity,
                               const starkcore_json *query, starkcore_json **out_entity, starkcore_errors **errors)
{
    return sendSingle(client, STARKCORE_METHOD_POST, resource_name, NULL, NULL, entity, query, out_entity, errors);
}

int starkcore_rest_post_sub_resource(const starkcore_client *client, const char *resource_name, const char *id,
                                     const char *sub_resource_name, const starkcore_json *entity,
                                     starkcore_json **out_entity, starkcore_errors **errors)
{
    if (id == NULL || sub_resource_name == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    return sendSingle(client, STARKCORE_METHOD_POST, resource_name, id, sub_resource_name, entity, NULL, out_entity, errors);
}

int starkcore_rest_patch_id(const starkcore_client *client, const char *resource_name, const char *id, const starkcore_json *payload,
                            const starkcore_json *query, starkcore_json **out_entity, starkcore_errors **errors)
{
    if (id == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    return sendSingle(client, STARKCORE_METHOD_PATCH, resource_name, id, NULL, payload, query, out_entity, errors);
}

int starkcore_rest_delete_id(const starkcore_client *client, const char *resource_name, const char *id, const starkcore_json *query,
                             starkcore_json **out_entity, starkcore_errors **errors)
{
    if (id == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    return sendSingle(client, STARKCORE_METHOD_DELETE, resource_name, id, NULL, NULL, query, out_entity, errors);
}
