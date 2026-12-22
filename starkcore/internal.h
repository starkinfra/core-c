/*
 * Internal surface. Nothing here is exported: the build hides every symbol by
 * default and only the starkcore_* entry points in include/starkcore.h are
 * made visible.
 */

#ifndef STARKCORE_INTERNAL_H
#define STARKCORE_INTERNAL_H

#include <stddef.h>
#if !defined(_WIN32)
#include <pthread.h>
#endif
#include "starkcore.h"
#include "starkecdsa.h"
/* the P-256 and P-384 keys this library accepts need ecdsa-c 0.2.0 or later */
#ifndef STARKECDSA_CURVE_SECP384R1
#error "core-c needs ecdsa-c 0.2.0 or later"
#endif
#include "cjson_prefix.h"
#include "cJSON.h"

/* utils/lock.c. On Win32 the single void* has the layout of an RTL_SRWLOCK,
   which keeps windows.h out of every translation unit. */
#if defined(_WIN32)
typedef struct {
    void *slim;
} StarkcoreLock;
#else
typedef struct {
    pthread_mutex_t mutex;
} StarkcoreLock;
#endif

int starkcoreLockInit(StarkcoreLock *lock);
void starkcoreLockAcquire(StarkcoreLock *lock);
void starkcoreLockRelease(StarkcoreLock *lock);

#define STARKCORE_USER_PROJECT 0
#define STARKCORE_USER_ORGANIZATION 1
#define STARKCORE_USER_MARKETPLACE_APP 2
#define STARKCORE_USER_PUBLIC 3
#define STARKCORE_USER_API_CLIENT 4

struct starkcore_user {
    int type;
    int environment;
    char *id;
    char *pem;
    char *workspaceId;
    char *authorizationId;
    char *accessId;
    starkecdsa_private_key *key;
};

/* Lives behind the const client so a read-only handle can still warm its
   cache: the client is immutable, the cache it points to is not. The lock is
   held across both the read-copy and the free-replace, so a webhook that
   forces a key refresh cannot free the PEM another thread is copying. */
typedef struct {
    char *publicKeyPem;
    StarkcoreLock lock;
} StarkcoreCache;

struct starkcore_client {
    int host;
    char *sdkVersion;
    const starkcore_user *user;
    char *apiVersion;
    int language;
    int timeout;
    char *prefix;
    int accessTimeStyle;
    size_t maxResponseSize;
    starkcore_transport_fn transport;
    void *transportContext;
    StarkcoreCache *cache;
};

struct starkcore_headers {
    char **names;
    char **values;
    int count;
    int capacity;
};

struct starkcore_request {
    int method;
    char *url;
    starkcore_headers *headers;
    char *body;
    size_t bodyLength;
};

struct starkcore_response {
    int status;
    unsigned char *content;
    size_t contentLength;
    starkcore_headers *headers;
};

struct starkcore_errors {
    char **codes;
    char **messages;
    int count;
};

struct starkcore_stream {
    const starkcore_client *client;
    char *resourceName;
    starkcore_json *query;
    int limit;
    int hasLimit;
    char *cursor;
    starkcore_json *page;
    int index;
    int finished;
    int fetchedOnce;
};

/* starkcore_json is an opaque alias for a cJSON node: no wrapper allocation, so
   borrowed pointers into a document stay valid for the document's lifetime. */
#define STARKCORE_TO_CJSON(json) ((cJSON *)(json))
#define STARKCORE_TO_CONST_CJSON(json) ((const cJSON *)(json))
#define STARKCORE_FROM_CJSON(node) ((starkcore_json *)(node))

/* buffer.c-style helpers, kept in utils/number.c and utils/headers.c */
char *starkcoreStrdup(const char *string);
char *starkcoreStrndup(const char *string, size_t length);
int starkcoreAppend(char **buffer, size_t *length, size_t *capacity, const char *bytes, size_t count);
int starkcoreAppendString(char **buffer, size_t *length, size_t *capacity, const char *string);

/* utils/number.c: locale-independent formatting, parsing and scrubbing */
int starkcoreFormatNumberPython(double value, char *out, size_t capacity);
int starkcoreParseNumberPython(const char *text, size_t length, double *out);
int starkcoreIsIntegral(double value);
int starkcoreFormatIntegral(double value, char *out, size_t capacity);
void starkcoreScrub(void *memory, size_t length);

/* utils/json.c */
int starkcoreJsonPythonDumpsSorted(const char *text, size_t length, char **out, size_t *outLength);
int starkcoreJsonIsFalsy(const starkcore_json *json);

/* utils/case.c: python's str.title() applied to one segment */
int starkcoreTitleSegment(const char *segment, size_t length, char **buffer, size_t *bufferLength, size_t *capacity);

/* utils/headers.c */
int starkcoreHeadersClone(const starkcore_headers *headers, starkcore_headers **out);

/* utils/request.c: fetch with raiseException=False semantics */
int starkcoreFetch(const starkcore_client *client, int method, const char *path,
                   const starkcore_json *payload, const starkcore_json *query, const char *prefix,
                   starkcore_response **out);

/* error.c */
int starkcoreErrorsFromJson(const cJSON *array, starkcore_errors **out);

/* utils/rest.c: fetch + check + json, shared by rest and parse */
int starkcoreFetchJson(const starkcore_client *client, int method, const char *path,
                       const starkcore_json *payload, const starkcore_json *query,
                       starkcore_json **out, starkcore_errors **errors);

#endif /* STARKCORE_INTERNAL_H */
