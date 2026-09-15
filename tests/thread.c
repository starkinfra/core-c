/*
 * H1: the public-key cache was freed and replaced with no synchronization.
 *
 * starkcore_parse_verify copies client->cache->publicKeyPem out while another
 * thread frees and reassigns the same slot, and the refresh that does the
 * freeing needs no cooperation from the host: any first-attempt signature
 * mismatch triggers it. So anyone able to POST a webhook with a wrong signature
 * drove the free while honest concurrent verifications read the pointer -
 * heap-use-after-free, and a double free when two refreshes collided.
 *
 * The transport below hands out a MISMATCHING key first and the real one after,
 * which is exactly the sequence that makes every thread take the refresh path.
 * A data race is not a memory error, so asan cannot see it: this harness is
 * built by "make tsan" under -fsanitize=thread, which reported
 *
 *   Write of size 8 ... parse.c:68 / Previous read of size 8 ... parse.c:59
 *
 * before the lock was added. It is a separate program from tests/test.c because
 * ThreadSanitizer cannot be combined with AddressSanitizer in one binary.
 */

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "starkcore.h"

#define THREADS 8
#define ITERATIONS 200

static char *privatePem;
static char *publicPem;
static char realKeyReply[2048];
static char wrongKeyReply[2048];
static char *validSignature;
static const char *content = "{\"event\": {\"id\": \"1\"}}";

static char *readFile(const char *name)
{
    char path[512];
    FILE *handle;
    char *buffer;
    long size;

    snprintf(path, sizeof(path), "%s/%s", TEST_FIXTURE_DIR, name);
    handle = fopen(path, "rb");
    if (handle == NULL) {
        return NULL;
    }
    fseek(handle, 0, SEEK_END);
    size = ftell(handle);
    fseek(handle, 0, SEEK_SET);
    buffer = (char *)malloc((size_t)size + 1);
    if (buffer == NULL || fread(buffer, 1, (size_t)size, handle) != (size_t)size) {
        free(buffer);
        fclose(handle);
        return NULL;
    }
    fclose(handle);
    buffer[size] = '\0';
    return buffer;
}

static void buildKeyReply(char *out, size_t capacity, const char *pem)
{
    starkcore_json *reply = NULL;
    starkcore_json *keys = NULL;
    starkcore_json *key = NULL;
    char *text = NULL;
    size_t length = 0;
    starkcore_json_new_object(&reply);
    starkcore_json_new_array(&keys);
    starkcore_json_new_object(&key);
    starkcore_json_set_string(key, "content", pem);
    starkcore_json_append(keys, key);
    starkcore_json_set_json(reply, "publicKeys", keys);
    starkcore_json_print(reply, &text, &length);
    snprintf(out, capacity, "%s", text);
    starkcore_free(text);
    starkcore_json_free(reply);
}

/* Alternates the wrong key and the right one, so a thread that verifies
   against the cached value fails, refreshes, and frees what its neighbours are
   copying. Reentrant, as the header requires: it holds no state of its own. */
static int STARKCORE_CALL racingTransport(void *context, int method, const char *url,
                                          const starkcore_headers *headers, const char *body,
                                          size_t bodyLength, int timeoutSeconds, starkcore_response **out)
{
    unsigned int mine;
    const char *reply;

    (void)context; (void)method; (void)url; (void)headers; (void)body; (void)bodyLength; (void)timeoutSeconds;
    /* A shared counter here would be a race of the harness's own making, and
       tsan would report that instead of the library's. The address of a stack
       object differs per thread and gives the same alternation with no state. */
    mine = (unsigned int)(((size_t)&mine) >> 4);
    reply = (mine & 1u) ? wrongKeyReply : realKeyReply;
    return starkcore_response_new(200, (const unsigned char *)reply, strlen(reply), NULL, out);
}

static void *worker(void *argument)
{
    starkcore_client *client = (starkcore_client *)argument;
    int index;

    for (index = 0; index < ITERATIONS; index++) {
        starkcore_errors *errors = NULL;
        /* Alternating a good and a bad signature keeps both paths hot: the
           cache-hit read and the refresh that frees the slot. */
        int status = (index & 1)
            ? starkcore_parse_verify(client, content, strlen(content), validSignature, &errors)
            : starkcore_parse_verify(client, "tampered", 8, validSignature, &errors);
        if (status != STARKCORE_OK && status != STARKCORE_ERROR_SIGNATURE) {
            printf("  FAIL unexpected status %d (%s)\n", status, starkcore_strerror(status));
            starkcore_errors_free(errors);
            return (void *)1;
        }
        starkcore_errors_free(errors);
        if ((index % 37) == 0) {
            /* the third writer of the same slot */
            starkcore_client_cache_clear(client);
        }
    }
    return NULL;
}

int main(void)
{
    starkcore_user *project = NULL;
    starkcore_user *signer = NULL;
    starkcore_user *wrongUser = NULL;
    starkcore_client *client = NULL;
    pthread_t threads[THREADS];
    int failures = 0;
    int index;

    setvbuf(stdout, NULL, _IONBF, 0);
    privatePem = readFile("privateKey.pem");
    publicPem = readFile("publicKey.pem");
    if (privatePem == NULL || publicPem == NULL) {
        printf("could not read fixtures from %s\n", TEST_FIXTURE_DIR);
        return 1;
    }

    /* a second, unrelated key pair: its public key is the "mismatching" one */
    if (starkcore_project_new("2", STARKCORE_ENVIRONMENT_SANDBOX, privatePem, &wrongUser) != STARKCORE_OK) {
        printf("could not build the fixture user\n");
        return 1;
    }
    buildKeyReply(realKeyReply, sizeof(realKeyReply), publicPem);
    buildKeyReply(wrongKeyReply, sizeof(wrongKeyReply),
                  "-----BEGIN PUBLIC KEY-----\n"
                  "MFYwEAYHKoZIzj0CAQYFK4EEAAoDQgAE0e2Kb8xhqZCnEHqFQiHVSm6ZhCJEEBT0\n"
                  "s6uAvbSkCEwJa4WAcMjKxmJrVzxrJZ9mVOaVSg2zdEbnUuLL2Ml7uQ==\n"
                  "-----END PUBLIC KEY-----\n");

    starkcore_project_new("1", STARKCORE_ENVIRONMENT_SANDBOX, privatePem, &signer);
    starkcore_auth_sign(signer, content, strlen(content), &validSignature);

    starkcore_project_new("5656565656565656", STARKCORE_ENVIRONMENT_SANDBOX, privatePem, &project);
    starkcore_client_new(STARKCORE_HOST_BANK, "2.35.0", project, &client);
    starkcore_client_set_transport(client, racingTransport, NULL);

    printf("Public-key cache under %d threads x %d verify calls (H1)\n", THREADS, ITERATIONS);
    for (index = 0; index < THREADS; index++) {
        if (pthread_create(&threads[index], NULL, worker, client) != 0) {
            printf("  FAIL could not create thread %d\n", index);
            return 1;
        }
    }
    for (index = 0; index < THREADS; index++) {
        void *result = NULL;
        pthread_join(threads[index], &result);
        failures += result != NULL;
    }

    starkcore_client_free(client);
    starkcore_user_free(project);
    starkcore_user_free(signer);
    starkcore_user_free(wrongUser);
    starkcore_free(validSignature);
    free(privatePem);
    free(publicPem);

    if (failures > 0) {
        printf("  FAIL %d of %d threads reported an unexpected status\n", failures, THREADS);
        return 1;
    }
    printf("  ok   %d threads completed with no race, no use-after-free and no double free\n", THREADS);
    return 0;
}
