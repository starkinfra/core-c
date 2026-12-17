#include <stdlib.h>
#include <string.h>
#include "internal.h"

const char *starkcore_strerror(int code)
{
    switch (code) {
    case STARKCORE_OK:
        return "ok";
    case STARKCORE_ERROR_ARGUMENT:
        return "a required argument was null or out of range";
    case STARKCORE_ERROR_MEMORY:
        return "out of memory";
    case STARKCORE_ERROR_ENCODING:
        return "the input was not valid JSON, base64, PEM or UTF-8";
    case STARKCORE_ERROR_ENVIRONMENT:
        return "select a valid environment: production, sandbox";
    case STARKCORE_ERROR_LANGUAGE:
        return "language must be one from en-US, pt-BR";
    case STARKCORE_ERROR_PRIVATE_KEY:
        return "private key must be a valid ECDSA string in SEC1 pem format (BEGIN EC PRIVATE KEY; PKCS#8 BEGIN PRIVATE KEY is not accepted), on secp256k1, prime256v1 or secp384r1";
    case STARKCORE_ERROR_USER:
        return "a user is required to access our API";
    case STARKCORE_ERROR_NO_TRANSPORT:
        return "no transport is set on the client; sending requires one";
    case STARKCORE_ERROR_TRANSPORT:
        return "the transport failed to complete the request";
    case STARKCORE_ERROR_INPUT:
        return "the API rejected the request (400); see the errors list";
    case STARKCORE_ERROR_INTERNAL_SERVER:
        return "Houston, we have a problem.";
    case STARKCORE_ERROR_UNKNOWN:
        return "unknown exception encountered";
    case STARKCORE_ERROR_SIGNATURE:
        return "the provided signature and content do not match the public key";
    case STARKCORE_ERROR_MISSING_KEY:
        return "the response did not carry the expected JSON key";
    case STARKCORE_ERROR_SIZE:
        return "the response exceeded the configured size limit";
    case STARKCORE_ERROR_INTERNAL:
        return "an internal library operation failed";
    default:
        return "unknown error";
    }
}

/* error.InputErrors: one Error(code, message) per item. A missing key is
   python's KeyError, reported as MISSING_KEY by the caller. */
int starkcoreErrorsFromJson(const cJSON *array, starkcore_errors **out)
{
    starkcore_errors *errors;
    int count;
    int index;

    if (!cJSON_IsArray(array)) {
        return STARKCORE_ERROR_ENCODING;
    }
    count = cJSON_GetArraySize(array);
    errors = (starkcore_errors *)calloc(1, sizeof(*errors));
    if (errors == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    errors->codes = (char **)calloc((size_t)(count > 0 ? count : 1), sizeof(char *));
    errors->messages = (char **)calloc((size_t)(count > 0 ? count : 1), sizeof(char *));
    if (errors->codes == NULL || errors->messages == NULL) {
        starkcore_errors_free(errors);
        return STARKCORE_ERROR_MEMORY;
    }
    for (index = 0; index < count; index++) {
        const cJSON *item = cJSON_GetArrayItem(array, index);
        const cJSON *code = cJSON_GetObjectItemCaseSensitive(item, "code");
        const cJSON *message = cJSON_GetObjectItemCaseSensitive(item, "message");
        if (!cJSON_IsString(code) || !cJSON_IsString(message)) {
            starkcore_errors_free(errors);
            return STARKCORE_ERROR_MISSING_KEY;
        }
        errors->codes[index] = starkcoreStrdup(code->valuestring);
        errors->messages[index] = starkcoreStrdup(message->valuestring);
        if (errors->codes[index] == NULL || errors->messages[index] == NULL) {
            starkcore_errors_free(errors);
            return STARKCORE_ERROR_MEMORY;
        }
        errors->count = index + 1;
    }
    *out = errors;
    return STARKCORE_OK;
}

int starkcore_errors_count(const starkcore_errors *errors)
{
    return errors == NULL ? 0 : errors->count;
}

const char *starkcore_errors_code_at(const starkcore_errors *errors, int index)
{
    if (errors == NULL || index < 0 || index >= errors->count) {
        return NULL;
    }
    return errors->codes[index];
}

const char *starkcore_errors_message_at(const starkcore_errors *errors, int index)
{
    if (errors == NULL || index < 0 || index >= errors->count) {
        return NULL;
    }
    return errors->messages[index];
}

void starkcore_errors_free(starkcore_errors *errors)
{
    int index;
    if (errors == NULL) {
        return;
    }
    for (index = 0; index < errors->count; index++) {
        free(errors->codes[index]);
        free(errors->messages[index]);
    }
    free(errors->codes);
    free(errors->messages);
    free(errors);
}
