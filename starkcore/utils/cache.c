/*
 * cache.py is a module-level dict with one key, shared by every host,
 * environment and user in the process. Here the same single entry lives on
 * the client instead: identical behaviour for one client, and no global
 * mutable state for the case python never had to consider - two clients for
 * different environments in one process.
 */

#include <stdlib.h>
#include "../internal.h"

void starkcore_client_cache_clear(starkcore_client *client)
{
    if (client == NULL) {
        return;
    }
    if (client->cache == NULL) {
        return;
    }
    /* Same lock as the parse path: clearing is one more free-replace. */
    starkcoreLockAcquire(&client->cache->lock);
    free(client->cache->publicKeyPem);
    client->cache->publicKeyPem = NULL;
    starkcoreLockRelease(&client->cache->lock);
}
