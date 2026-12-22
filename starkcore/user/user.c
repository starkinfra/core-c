/*
 * The five credential types of starkcore/user/. Their one behavioural
 * difference is the access id (request.py signs and sends it), so it is
 * computed once at construction and stored verbatim.
 */

#include <stdlib.h>
#include <string.h>
#include "../internal.h"

static int checkEnvironment(int environment)
{
    if (environment != STARKCORE_ENVIRONMENT_PRODUCTION && environment != STARKCORE_ENVIRONMENT_SANDBOX) {
        return STARKCORE_ERROR_ENVIRONMENT;
    }
    return STARKCORE_OK;
}

static int isEmpty(const char *string)
{
    return string == NULL || string[0] == '\0';
}

static int buildAccessId(starkcore_user *user)
{
    size_t capacity = 0;
    size_t length = 0;
    char *buffer = NULL;
    int status = STARKCORE_OK;

    switch (user->type) {
    case STARKCORE_USER_PROJECT:
        status = starkcoreAppendString(&buffer, &length, &capacity, "project/");
        if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &length, &capacity, user->id); }
        break;
    case STARKCORE_USER_ORGANIZATION:
        status = starkcoreAppendString(&buffer, &length, &capacity, "organization/");
        if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &length, &capacity, user->id); }
        if (status == STARKCORE_OK && !isEmpty(user->workspaceId)) {
            status = starkcoreAppendString(&buffer, &length, &capacity, "/workspace/");
            if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &length, &capacity, user->workspaceId); }
        }
        break;
    case STARKCORE_USER_API_CLIENT:
        status = starkcoreAppendString(&buffer, &length, &capacity, "api-client/");
        if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &length, &capacity, user->id); }
        if (status == STARKCORE_OK && !isEmpty(user->workspaceId)) {
            status = starkcoreAppendString(&buffer, &length, &capacity, "/workspace/");
            if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &length, &capacity, user->workspaceId); }
        }
        break;
    case STARKCORE_USER_MARKETPLACE_APP:
        /* the authorization id replaces the app id, it is not appended to it */
        if (!isEmpty(user->authorizationId)) {
            status = starkcoreAppendString(&buffer, &length, &capacity, "marketplace-app-authorization/");
            if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &length, &capacity, user->authorizationId); }
            break;
        }
        status = starkcoreAppendString(&buffer, &length, &capacity, "marketplace-app/");
        if (status == STARKCORE_OK) { status = starkcoreAppendString(&buffer, &length, &capacity, user->id); }
        break;
    default:
        return STARKCORE_OK;
    }
    if (status != STARKCORE_OK) {
        free(buffer);
        return status;
    }
    user->accessId = buffer;
    return STARKCORE_OK;
}

static int newUser(int type, const char *id, int environment, const char *pem,
                   const char *workspaceId, const char *authorizationId, starkcore_user **out)
{
    starkcore_user *user;
    int status;

    if (out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    status = checkEnvironment(environment);
    if (status != STARKCORE_OK) {
        return status;
    }
    user = (starkcore_user *)calloc(1, sizeof(*user));
    if (user == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    user->type = type;
    user->environment = environment;

    if (type != STARKCORE_USER_PUBLIC) {
        if (isEmpty(id) || pem == NULL) {
            starkcore_user_free(user);
            return STARKCORE_ERROR_ARGUMENT;
        }
        /* the pem must parse as a secp256k1, prime256v1 or secp384r1 key; unlike
           core-python's checks.check_private_key, which still demands secp256k1 */
        if (starkecdsa_private_key_from_pem(pem, &user->key) != STARKECDSA_OK) {
            starkcore_user_free(user);
            return STARKCORE_ERROR_PRIVATE_KEY;
        }
        user->id = starkcoreStrdup(id);
        user->pem = starkcoreStrdup(pem);
        if (user->id == NULL || user->pem == NULL) {
            starkcore_user_free(user);
            return STARKCORE_ERROR_MEMORY;
        }
    }
    if (!isEmpty(workspaceId)) {
        user->workspaceId = starkcoreStrdup(workspaceId);
        if (user->workspaceId == NULL) {
            starkcore_user_free(user);
            return STARKCORE_ERROR_MEMORY;
        }
    }
    if (!isEmpty(authorizationId)) {
        user->authorizationId = starkcoreStrdup(authorizationId);
        if (user->authorizationId == NULL) {
            starkcore_user_free(user);
            return STARKCORE_ERROR_MEMORY;
        }
    }
    status = buildAccessId(user);
    if (status != STARKCORE_OK) {
        starkcore_user_free(user);
        return status;
    }
    *out = user;
    return STARKCORE_OK;
}

int starkcore_project_new(const char *id, int environment, const char *private_key_pem, starkcore_user **out)
{
    return newUser(STARKCORE_USER_PROJECT, id, environment, private_key_pem, NULL, NULL, out);
}

int starkcore_organization_new(const char *id, int environment, const char *private_key_pem, const char *workspace_id, starkcore_user **out)
{
    return newUser(STARKCORE_USER_ORGANIZATION, id, environment, private_key_pem, workspace_id, NULL, out);
}

int starkcore_organization_replace(const starkcore_user *organization, const char *workspace_id, starkcore_user **out)
{
    if (organization == NULL || organization->type != STARKCORE_USER_ORGANIZATION) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    return newUser(STARKCORE_USER_ORGANIZATION, organization->id, organization->environment, organization->pem, workspace_id, NULL, out);
}

int starkcore_api_client_new(const char *id, int environment, const char *private_key_pem, const char *workspace_id, starkcore_user **out)
{
    return newUser(STARKCORE_USER_API_CLIENT, id, environment, private_key_pem, workspace_id, NULL, out);
}

int starkcore_api_client_replace(const starkcore_user *api_client, const char *workspace_id, starkcore_user **out)
{
    if (api_client == NULL || api_client->type != STARKCORE_USER_API_CLIENT) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    return newUser(STARKCORE_USER_API_CLIENT, api_client->id, api_client->environment, api_client->pem, workspace_id, NULL, out);
}

int starkcore_marketplace_app_new(const char *id, int environment, const char *private_key_pem, const char *authorization_id, starkcore_user **out)
{
    return newUser(STARKCORE_USER_MARKETPLACE_APP, id, environment, private_key_pem, NULL, authorization_id, out);
}

int starkcore_marketplace_app_replace(const starkcore_user *app, const char *authorization_id, starkcore_user **out)
{
    if (app == NULL || app->type != STARKCORE_USER_MARKETPLACE_APP) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    return newUser(STARKCORE_USER_MARKETPLACE_APP, app->id, app->environment, app->pem, NULL, authorization_id, out);
}

int starkcore_public_user_new(int environment, starkcore_user **out)
{
    return newUser(STARKCORE_USER_PUBLIC, NULL, environment, NULL, NULL, NULL, out);
}

const char *starkcore_user_access_id(const starkcore_user *user)
{
    return user == NULL ? NULL : user->accessId;
}

int starkcore_user_environment(const starkcore_user *user)
{
    return user == NULL ? STARKCORE_ERROR_ARGUMENT : user->environment;
}

int starkcore_user_is_public(const starkcore_user *user)
{
    return user != NULL && user->type == STARKCORE_USER_PUBLIC;
}

void starkcore_user_free(starkcore_user *user)
{
    if (user == NULL) {
        return;
    }
    /* The only long-lived plaintext copy of the customer's signing key. A plain
       memset before a free is the construct CWE-14 and CERT MSC06-C describe as
       deletable: the object's lifetime ends at the free, so a compiler may drop
       the store. starkcoreScrub writes through a volatile pointer, which is an
       access to a volatile object and cannot be dropped.

       Not starkecdsa_free_secret: this is core-c's own malloc, and releasing it
       through the other library would cross C runtimes on Windows. */
    if (user->pem != NULL) {
        starkcoreScrub(user->pem, strlen(user->pem));
    }
    starkecdsa_private_key_free(user->key);
    free(user->id);
    free(user->pem);
    user->pem = NULL;
    free(user->workspaceId);
    free(user->authorizationId);
    free(user->accessId);
    free(user);
}

int starkcore_check_private_key(const char *pem)
{
    starkecdsa_private_key *key = NULL;
    if (pem == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (starkecdsa_private_key_from_pem(pem, &key) != STARKECDSA_OK) {
        return STARKCORE_ERROR_PRIVATE_KEY;
    }
    starkecdsa_private_key_free(key);
    return STARKCORE_OK;
}
