/*
 * The one mutual-exclusion primitive in the library, behind three functions so
 * the platform choice lives in exactly one file.
 *
 * It exists for the public-key cache: starkcore_parse_verify frees and replaces
 * client->cache->publicKeyPem whenever a first-attempt signature check fails,
 * which any inbound webhook can drive, while other threads read the same slot.
 *
 * There is no destroy entry point on purpose. A SRWLOCK has none at all, and a
 * default pthread mutex owns nothing beyond the storage it sits in - storage the
 * client's cache allocation already owns and frees. Adding a fourth function
 * would buy a call that is a no-op on every platform this builds for.
 */

#include "../internal.h"

#if defined(_WIN32)

#include <windows.h>

/* StarkcoreLock carries one void* so internal.h does not have to include
   windows.h; RTL_SRWLOCK is exactly one PVOID, so the layouts coincide. */
int starkcoreLockInit(StarkcoreLock *lock)
{
    InitializeSRWLock((PSRWLOCK)&lock->slim);
    return STARKCORE_OK;
}

void starkcoreLockAcquire(StarkcoreLock *lock)
{
    AcquireSRWLockExclusive((PSRWLOCK)&lock->slim);
}

void starkcoreLockRelease(StarkcoreLock *lock)
{
    ReleaseSRWLockExclusive((PSRWLOCK)&lock->slim);
}

#else

int starkcoreLockInit(StarkcoreLock *lock)
{
    return pthread_mutex_init(&lock->mutex, NULL) == 0 ? STARKCORE_OK : STARKCORE_ERROR_INTERNAL;
}

/* The return code is ignored: the only documented failures are misuse of an
   uninitialized or recursively taken mutex, and the caller has no recovery. */
void starkcoreLockAcquire(StarkcoreLock *lock)
{
    (void)pthread_mutex_lock(&lock->mutex);
}

void starkcoreLockRelease(StarkcoreLock *lock)
{
    (void)pthread_mutex_unlock(&lock->mutex);
}

#endif
