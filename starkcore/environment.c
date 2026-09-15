#include <stdlib.h>
#include <string.h>
#include "internal.h"

int starkcore_abi_version(void)
{
    return STARKCORE_ABI_VERSION;
}

const char *starkcore_version(void)
{
    /* One definition, in the public header: the Makefile reads the same line for
       the soname, so a bumped version cannot reach the wire half-applied. */
    return STARKCORE_VERSION;
}

void starkcore_free(void *pointer)
{
    free(pointer);
}

int starkcore_environment_from_string(const char *name, int *out)
{
    if (name == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (strcmp(name, "production") == 0) {
        *out = STARKCORE_ENVIRONMENT_PRODUCTION;
        return STARKCORE_OK;
    }
    if (strcmp(name, "sandbox") == 0) {
        *out = STARKCORE_ENVIRONMENT_SANDBOX;
        return STARKCORE_OK;
    }
    return STARKCORE_ERROR_ENVIRONMENT;
}

const char *starkcore_environment_to_string(int environment)
{
    if (environment == STARKCORE_ENVIRONMENT_PRODUCTION) {
        return "production";
    }
    if (environment == STARKCORE_ENVIRONMENT_SANDBOX) {
        return "sandbox";
    }
    return NULL;
}

int starkcore_language_from_string(const char *tag, int *out)
{
    if (tag == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (strcmp(tag, "en-US") == 0) {
        *out = STARKCORE_LANGUAGE_EN_US;
        return STARKCORE_OK;
    }
    if (strcmp(tag, "pt-BR") == 0) {
        *out = STARKCORE_LANGUAGE_PT_BR;
        return STARKCORE_OK;
    }
    return STARKCORE_ERROR_LANGUAGE;
}

const char *starkcore_language_to_string(int language)
{
    if (language == STARKCORE_LANGUAGE_EN_US) {
        return "en-US";
    }
    if (language == STARKCORE_LANGUAGE_PT_BR) {
        return "pt-BR";
    }
    return NULL;
}
