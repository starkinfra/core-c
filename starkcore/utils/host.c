#include "../internal.h"

const char *starkcore_host_service(int host)
{
    switch (host) {
    case STARKCORE_HOST_BANK:
        return "starkbank";
    case STARKCORE_HOST_INFRA:
        return "starkinfra";
    case STARKCORE_HOST_SIGN:
        return "starksign";
    default:
        return NULL;
    }
}

const char *starkcore_host_name(int host)
{
    switch (host) {
    case STARKCORE_HOST_BANK:
        return "bank";
    case STARKCORE_HOST_INFRA:
        return "infra";
    case STARKCORE_HOST_SIGN:
        return "sign";
    default:
        return NULL;
    }
}
