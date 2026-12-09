/*
 * starkcore - transport, signing and serialization for the Stark Bank,
 * Stark Infra and Stark Sign APIs. C member of the starkcore tier; the
 * behavioural reference is core-python's starkcore package, followed exactly
 * on the wire.
 *
 * This header is the ABI and follows the same restrictions as starkecdsa.h:
 *
 *   - C89 constructs only: no // comments, no inline, no variadic macros,
 *     no bool, no stdint, no designated initializers
 *   - no long anywhere: long is 32 bits on Win64 and 64 bits on LP64
 *   - every object is an opaque pointer, so layout never crosses the boundary
 *   - every buffer this library allocates is released with starkcore_free,
 *     never the caller's free: on Windows the two may be different runtimes
 *   - no HTTP and no TLS. The host supplies a transport, or links the
 *     optional curl transport. Signing works with no transport at all.
 *   - no global mutable state: everything hangs off a client handle, so two
 *     users, environments or hosts can be live in one process
 *
 * Threading contract
 * ------------------
 * There is no library-wide lock and no global state, so what may be shared is
 * a property of each handle:
 *
 *   - starkcore_user and starkcore_client may be shared across threads. Both
 *     are immutable once built, and the one piece of mutable state behind a
 *     client - the cached Stark public key - is guarded by a lock the client
 *     owns. Concurrent starkcore_parse_verify calls on one client are safe.
 *   - starkcore_request, starkcore_response, starkcore_headers, starkcore_json,
 *     starkcore_errors and starkcore_stream are single-owner. One thread builds
 *     and frees each handle; two threads must not touch the same one, and a
 *     stream in particular carries the page and cursor of an iteration in
 *     progress.
 *   - starkcore_parse_verify and starkcore_parse_public_key WRITE to the
 *     client: they fetch and cache the public key, and a signature mismatch
 *     makes them replace it. They take a const starkcore_client * because the
 *     client itself is unchanged - the cache it points at is not - and they
 *     take the cache lock for both the read and the replace.
 *   - the client's setters (starkcore_client_set_*) are not locked. Configure a
 *     client on one thread before publishing it to others.
 *   - the host's starkcore_transport_fn must be reentrant, since several
 *     threads may be inside it at once on one shared client.
 */

#ifndef STARKCORE_H
#define STARKCORE_H

#include <stddef.h>

#if defined(_WIN32)
#  if defined(STARKCORE_BUILD_SHARED)
#    define STARKCORE_API __declspec(dllexport)
#  elif defined(STARKCORE_USE_SHARED)
#    define STARKCORE_API __declspec(dllimport)
#  else
#    define STARKCORE_API
#  endif
#else
#  if defined(STARKCORE_BUILD_SHARED)
#    define STARKCORE_API __attribute__((visibility("default")))
#  else
#    define STARKCORE_API
#  endif
#endif

/* Explicit on Win32, where a Delphi or .NET host may default elsewhere. */
#if defined(_WIN32) && !defined(_WIN64)
#  define STARKCORE_CALL __cdecl
#else
#  define STARKCORE_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------- return codes */
/* Every function returns STARKCORE_OK or a negative value. */

#define STARKCORE_OK                       0
#define STARKCORE_ERROR_ARGUMENT         (-1)   /* NULL or out-of-range argument */
#define STARKCORE_ERROR_MEMORY           (-2)   /* allocation failed */
#define STARKCORE_ERROR_ENCODING         (-3)   /* malformed JSON, base64, PEM or UTF-8 */
#define STARKCORE_ERROR_ENVIRONMENT      (-4)   /* checks.check_environment */
#define STARKCORE_ERROR_LANGUAGE         (-5)   /* checks.check_language */
#define STARKCORE_ERROR_PRIVATE_KEY      (-6)   /* checks.check_private_key */
#define STARKCORE_ERROR_USER             (-7)   /* checks.check_user, or a user with no access id */
#define STARKCORE_ERROR_NO_TRANSPORT     (-8)   /* a send was attempted with no transport set */
#define STARKCORE_ERROR_TRANSPORT        (-9)   /* the transport failed; python's synthetic status 0 */
#define STARKCORE_ERROR_INPUT           (-10)   /* HTTP 400; error.InputErrors */
#define STARKCORE_ERROR_INTERNAL_SERVER (-11)   /* HTTP 500; error.InternalServerError */
#define STARKCORE_ERROR_UNKNOWN         (-12)   /* any other non-200; error.UnknownError */
#define STARKCORE_ERROR_SIGNATURE       (-13)   /* error.InvalidSignatureError */
#define STARKCORE_ERROR_MISSING_KEY     (-14)   /* expected JSON envelope key absent; python's KeyError */
#define STARKCORE_ERROR_SIZE            (-15)   /* response or document exceeded a configured limit */
#define STARKCORE_ERROR_INTERNAL        (-16)

/* Bumped only when the layout or meaning of anything above changes. */
#define STARKCORE_ABI_VERSION 1

/* Release of the library itself, so a host can #if on it at compile time and
   not only read starkcore_version() at run time. The Makefile parses this line
   for the archive version and the ELF soname, so it is the single source. */
#define STARKCORE_VERSION "0.1.1"

/* ----------------------------------------------------------- enumerations */

#define STARKCORE_HOST_BANK   0                 /* utils/host.py: service starkbank */
#define STARKCORE_HOST_INFRA  1                 /* service starkinfra */
#define STARKCORE_HOST_SIGN   2                 /* service starksign */

#define STARKCORE_ENVIRONMENT_PRODUCTION 0      /* environment.py */
#define STARKCORE_ENVIRONMENT_SANDBOX    1

#define STARKCORE_LANGUAGE_EN_US 0              /* the only two Accept-Language values accepted */
#define STARKCORE_LANGUAGE_PT_BR 1

#define STARKCORE_METHOD_GET    0
#define STARKCORE_METHOD_POST   1
#define STARKCORE_METHOD_PUT    2
#define STARKCORE_METHOD_PATCH  3
#define STARKCORE_METHOD_DELETE 4

#define STARKCORE_JSON_NULL   0
#define STARKCORE_JSON_FALSE  1
#define STARKCORE_JSON_TRUE   2
#define STARKCORE_JSON_NUMBER 3
#define STARKCORE_JSON_STRING 4
#define STARKCORE_JSON_ARRAY  5
#define STARKCORE_JSON_OBJECT 6

/*
 * Access-Time shape. core-python sends str(time.time()), fractional seconds;
 * core-go and core-node send whole seconds. Both are accepted by the API.
 * The default follows the normative core. Either form is printed from
 * integers, never through a locale-dependent float conversion.
 */
#define STARKCORE_ACCESS_TIME_FRACTIONAL 0      /* "1757936545.123456" (core-python, default) */
#define STARKCORE_ACCESS_TIME_SECONDS    1      /* "1757936545"        (core-go, core-node) */

/* -------------------------------------------------------- opaque handles */

typedef struct starkcore_user starkcore_user;
typedef struct starkcore_client starkcore_client;
typedef struct starkcore_headers starkcore_headers;
typedef struct starkcore_request starkcore_request;
typedef struct starkcore_response starkcore_response;
typedef struct starkcore_errors starkcore_errors;
typedef struct starkcore_stream starkcore_stream;
typedef struct starkcore_json starkcore_json;

/* -------------------------------------------------------------- library */

STARKCORE_API int STARKCORE_CALL starkcore_abi_version(void);
/* Refuse to run if this differs from the STARKCORE_ABI_VERSION you compiled against. */

STARKCORE_API const char * STARKCORE_CALL starkcore_version(void);
/* Library version string, always STARKCORE_VERSION; NOT the sdk_version in the User-Agent. */

STARKCORE_API const char * STARKCORE_CALL starkcore_strerror(int code);
/* Static English description of a return code; never NULL, never freed. */

STARKCORE_API void STARKCORE_CALL starkcore_free(void *pointer);
/* Releases any buffer or string this library returned through an out parameter. */

/* ---------------------------------------------------------- environment */

STARKCORE_API int STARKCORE_CALL starkcore_environment_from_string(const char *name, int *out);
/* "production"/"sandbox" to a STARKCORE_ENVIRONMENT_* value; for hosts passing config text. */

STARKCORE_API const char * STARKCORE_CALL starkcore_environment_to_string(int environment);
/* Inverse; NULL for an unknown value. */

STARKCORE_API int STARKCORE_CALL starkcore_language_from_string(const char *tag, int *out);
/* "en-US"/"pt-BR" only, matching checks.check_language; anything else is an error. */

STARKCORE_API const char * STARKCORE_CALL starkcore_language_to_string(int language);
/* Inverse; NULL for an unknown value. */

STARKCORE_API const char * STARKCORE_CALL starkcore_host_service(int host);
/* STARKCORE_HOST_* to "starkbank"/"starkinfra"/"starksign", the URL service name. */

STARKCORE_API const char * STARKCORE_CALL starkcore_host_name(int host);
/* STARKCORE_HOST_* to "bank"/"infra"/"sign", the bare token the User-Agent carries. */

STARKCORE_API int STARKCORE_CALL starkcore_check_private_key(const char *pem);
/* OK when pem parses as a secp256k1 EC private key; mirrors checks.check_private_key. */

/* ---------------------------------------------------------------- user */

STARKCORE_API int STARKCORE_CALL starkcore_project_new(const char *id, int environment, const char *private_key_pem, starkcore_user **out);
/* Project credential; access id is "project/{id}", unconditionally. */

STARKCORE_API int STARKCORE_CALL starkcore_organization_new(const char *id, int environment, const char *private_key_pem, const char *workspace_id, starkcore_user **out);
/* Organization credential; NULL or "" for workspace_id omits the "/workspace/{id}" segment. */

STARKCORE_API int STARKCORE_CALL starkcore_organization_replace(const starkcore_user *organization, const char *workspace_id, starkcore_user **out);
/* New Organization with the same id, environment and key and a different workspace; original untouched. */

STARKCORE_API int STARKCORE_CALL starkcore_marketplace_app_new(const char *id, int environment, const char *private_key_pem, const char *authorization_id, starkcore_user **out);
/* MarketplaceApp credential; a non-empty authorization_id switches the access id to
   "marketplace-app-authorization/{authorization_id}" - the authorization id, not the app id. */

STARKCORE_API int STARKCORE_CALL starkcore_marketplace_app_replace(const starkcore_user *app, const char *authorization_id, starkcore_user **out);
/* New MarketplaceApp with a different authorization id; original untouched. */

STARKCORE_API int STARKCORE_CALL starkcore_public_user_new(int environment, starkcore_user **out);
/* Unauthenticated user: no id, no key. Requests carry no Access-* headers at all. */

STARKCORE_API const char * STARKCORE_CALL starkcore_user_access_id(const starkcore_user *user);
/* The exact Access-Id header value; NULL for a public user. Borrowed, valid while user lives. */

STARKCORE_API int STARKCORE_CALL starkcore_user_environment(const starkcore_user *user);
/* STARKCORE_ENVIRONMENT_* of this credential; selects the base URL. */

STARKCORE_API int STARKCORE_CALL starkcore_user_is_public(const starkcore_user *user);
/* Nonzero for a public user. Keyed off an explicit type tag, never off a missing id. */

STARKCORE_API void STARKCORE_CALL starkcore_user_free(starkcore_user *user);
/* Zeroes the private key material before releasing it. */

/* ------------------------------------------------------------ transport */

typedef int (STARKCORE_CALL *starkcore_transport_fn)(
    void *context,
    int method,
    const char *url,
    const starkcore_headers *headers,
    const char *body,
    size_t body_len,
    int timeout_seconds,
    starkcore_response **out);
/* Host HTTP hook: perform exactly one request, build a response with
   starkcore_response_new, and return STARKCORE_OK. Return
   STARKCORE_ERROR_TRANSPORT on any network, DNS, TLS or timeout failure.
   Must write body_len bytes of body verbatim: those bytes were signed.
   Must be reentrant if the host calls this library from several threads. */

STARKCORE_API int STARKCORE_CALL starkcore_transport_curl(void *context, int method, const char *url, const starkcore_headers *headers, const char *body, size_t body_len, int timeout_seconds, starkcore_response **out);
/* Optional libcurl transport; present only in a build made with STARKCORE_WITH_CURL. */

/* -------------------------------------------------------------- client */

STARKCORE_API int STARKCORE_CALL starkcore_client_new(int host, const char *sdk_version, const starkcore_user *user, starkcore_client **out);
/* The per-call context the product SDKs inject: host, sdk version, user. Defaults:
   api_version "v2", language en-US, timeout 15s, fractional Access-Time, no transport.
   The user handle is borrowed and must outlive the client. */

STARKCORE_API int STARKCORE_CALL starkcore_client_set_transport(starkcore_client *client, starkcore_transport_fn transport, void *context);
/* Installs the host HTTP hook. Without it, only build-and-sign calls work. */

STARKCORE_API int STARKCORE_CALL starkcore_client_set_api_version(starkcore_client *client, const char *api_version);
/* Path segment after the host; "v2" unless a resource needs otherwise. */

STARKCORE_API int STARKCORE_CALL starkcore_client_set_language(starkcore_client *client, int language);
/* Accept-Language for every request from this client. */

STARKCORE_API int STARKCORE_CALL starkcore_client_set_timeout(starkcore_client *client, int seconds);
/* Per-request timeout handed to the transport; 15 by default. */

STARKCORE_API int STARKCORE_CALL starkcore_client_set_user_agent_prefix(starkcore_client *client, const char *prefix);
/* Leading User-Agent token, e.g. "Joker"; NULL or "" for none. */

STARKCORE_API int STARKCORE_CALL starkcore_client_set_access_time_style(starkcore_client *client, int style);
/* STARKCORE_ACCESS_TIME_*; fractional (python) by default. */

STARKCORE_API int STARKCORE_CALL starkcore_client_set_max_response_size(starkcore_client *client, size_t bytes);
/* Rejects larger bodies with STARKCORE_ERROR_SIZE; 0, the default, disables the cap. */

STARKCORE_API int STARKCORE_CALL starkcore_client_set_user(starkcore_client *client, const starkcore_user *user);
/* Swaps the credential, for a workspace hop without rebuilding the client. */

STARKCORE_API void STARKCORE_CALL starkcore_client_cache_clear(starkcore_client *client);
/* Drops the cached Stark public key held by this client. */

STARKCORE_API void STARKCORE_CALL starkcore_client_free(starkcore_client *client);
/* Releases the client; does not free the borrowed user. */

/* ------------------------------------------------------------- headers */

STARKCORE_API int STARKCORE_CALL starkcore_headers_new(starkcore_headers **out);
/* Empty, insertion-ordered, case-insensitive header list. */

STARKCORE_API int STARKCORE_CALL starkcore_headers_set(starkcore_headers *headers, const char *name, const char *value);
/* Adds or replaces one header. */

STARKCORE_API const char * STARKCORE_CALL starkcore_headers_get(const starkcore_headers *headers, const char *name);
/* Value for a name, case-insensitively; NULL when absent. Borrowed. */

STARKCORE_API int STARKCORE_CALL starkcore_headers_count(const starkcore_headers *headers);
/* Number of headers, for iteration by a host building its own request. */

STARKCORE_API const char * STARKCORE_CALL starkcore_headers_name_at(const starkcore_headers *headers, int index);
/* Name at index; NULL when out of range. Borrowed. */

STARKCORE_API const char * STARKCORE_CALL starkcore_headers_value_at(const starkcore_headers *headers, int index);
/* Value at index; NULL when out of range. Borrowed. */

STARKCORE_API void STARKCORE_CALL starkcore_headers_free(starkcore_headers *headers);
/* Releases a header list you created or received ownership of. */

/* ---------------------------------------------- authentication (public) */
/* First class and independent of everything else: a host with its own HTTP
   client can sign correctly without ever touching request or rest. */

STARKCORE_API int STARKCORE_CALL starkcore_auth_access_time(int style, char **out);
/* Current Unix time in the given shape, printed from integers. Free with starkcore_free. */

STARKCORE_API int STARKCORE_CALL starkcore_auth_message(const starkcore_user *user, const char *access_time, const char *body, size_t body_len, char **out, size_t *out_len);
/* The signed message "{access_id}:{access_time}:{body}" - exactly two colons, no trailing
   newline, body verbatim (request.py:87). An empty body ends it in ':'. */

STARKCORE_API int STARKCORE_CALL starkcore_auth_sign(const starkcore_user *user, const char *message, size_t message_len, char **out);
/* base64(DER(SEQUENCE{INTEGER r, INTEGER s})), low-s, no recovery byte: the Access-Signature value. */

STARKCORE_API int STARKCORE_CALL starkcore_auth_headers(const starkcore_user *user, int style, const char *body, size_t body_len, starkcore_headers **out);
/* Access-Id, Access-Time and Access-Signature over exactly these body bytes.
   Returns an EMPTY header list for a public user (request.py:83-84). */

STARKCORE_API int STARKCORE_CALL starkcore_auth_headers_at(const starkcore_user *user, const char *access_time, const char *body, size_t body_len, starkcore_headers **out);
/* Same, with a caller-supplied access time, so signatures are reproducible in tests. */

STARKCORE_API int STARKCORE_CALL starkcore_auth_verify(const char *public_key_pem, const char *content, size_t content_len, const char *signature_base64);
/* Verifies an inbound signature over content; OK, or STARKCORE_ERROR_SIGNATURE. */

/* ----------------------------------------------- request (build + send) */

STARKCORE_API int STARKCORE_CALL starkcore_request_build(const starkcore_client *client, int method, const char *path, const char *body, size_t body_len, const starkcore_json *query, const char *prefix, starkcore_request **out);
/* Resolves the URL, builds User-Agent / Accept-Language / Content-Type, signs the body
   bytes. Sends nothing, needs no transport. path is joined as "{base}/{path}", exactly as
   request.py:40 does - a leading '/' therefore produces a double slash, as in python. */

STARKCORE_API int STARKCORE_CALL starkcore_request_build_json(const starkcore_client *client, int method, const char *path, const starkcore_json *payload, const starkcore_json *query, const char *prefix, starkcore_request **out);
/* Same, printing payload once. A NULL payload, or an empty object or array, signs and
   sends "" - never "null" or "{}" (request.py:51). */

STARKCORE_API int STARKCORE_CALL starkcore_request_method(const starkcore_request *request);
/* STARKCORE_METHOD_* of a built request. */

STARKCORE_API const char * STARKCORE_CALL starkcore_request_url(const starkcore_request *request);
/* Absolute URL including the query string. Borrowed. */

STARKCORE_API const starkcore_headers * STARKCORE_CALL starkcore_request_headers(const starkcore_request *request);
/* All headers, auth included. Borrowed. */

STARKCORE_API const char * STARKCORE_CALL starkcore_request_body(const starkcore_request *request, size_t *out_len);
/* The exact bytes that were signed and must be written to the socket. Borrowed. */

STARKCORE_API int STARKCORE_CALL starkcore_request_send(const starkcore_client *client, const starkcore_request *request, starkcore_response **out);
/* Hands the request to the client's transport; one attempt, no retries. */

STARKCORE_API void STARKCORE_CALL starkcore_request_free(starkcore_request *request);
/* Releases a built request. */

STARKCORE_API int STARKCORE_CALL starkcore_fetch(const starkcore_client *client, int method, const char *path, const starkcore_json *payload, const starkcore_json *query, const char *prefix, starkcore_response **out);
/* build_json + send in one call, and the raw escape hatch: it maps no status onto an
   error, which is rest.py's get_raw/post_raw/patch_raw/put_raw/delete_raw with
   raiseException=False. */

/* ----------------------------------------------------------- response */

STARKCORE_API int STARKCORE_CALL starkcore_response_new(int status, const unsigned char *content, size_t content_len, const starkcore_headers *headers, starkcore_response **out);
/* Built by a host transport from what it received; headers may be NULL. Copies content. */

STARKCORE_API int STARKCORE_CALL starkcore_response_status(const starkcore_response *response);
/* HTTP status as received; 0 for a transport failure. */

STARKCORE_API const unsigned char * STARKCORE_CALL starkcore_response_content(const starkcore_response *response, size_t *out_len);
/* Raw body bytes, unparsed: this is what get_content returns for PDFs and QR codes. Borrowed. */

STARKCORE_API const char * STARKCORE_CALL starkcore_response_header(const starkcore_response *response, const char *name);
/* One response header, case-insensitively; NULL when absent or unrecorded. Borrowed. */

STARKCORE_API int STARKCORE_CALL starkcore_response_json(const starkcore_response *response, starkcore_json **out);
/* Parses the body as JSON; STARKCORE_ERROR_ENCODING when it is not JSON. Caller owns the result. */

STARKCORE_API int STARKCORE_CALL starkcore_response_check(const starkcore_response *response, starkcore_errors **out_errors);
/* Maps status the way fetch's raiseException path does (request.py:73-79): OK for 200;
   ERROR_INTERNAL_SERVER for 500; ERROR_INPUT for 400 with out_errors populated from
   json["errors"]; ERROR_UNKNOWN for anything else. As in python, a 400 whose body is not
   JSON yields ERROR_ENCODING and one without "errors" yields ERROR_MISSING_KEY.
   out_errors may be NULL. */

STARKCORE_API void STARKCORE_CALL starkcore_response_free(starkcore_response *response);
/* Releases a response. */

/* -------------------------------------------------------------- errors */

STARKCORE_API int STARKCORE_CALL starkcore_errors_count(const starkcore_errors *errors);
/* Number of API errors carried by a 400 response. */

STARKCORE_API const char * STARKCORE_CALL starkcore_errors_code_at(const starkcore_errors *errors, int index);
/* Error code at index, e.g. "invalidAmount". Borrowed. */

STARKCORE_API const char * STARKCORE_CALL starkcore_errors_message_at(const starkcore_errors *errors, int index);
/* Human-readable message at index, in the request's Accept-Language. Borrowed. */

STARKCORE_API void STARKCORE_CALL starkcore_errors_free(starkcore_errors *errors);
/* Releases an error list. */

/* ---------------------------------------------------------------- rest */
/* One function per REST shape, as in rest.py, returning JSON handles: C has
   no reflection, so hydration into typed structs belongs to sdk-c. Every
   function unwraps the {name}/{namePlural} envelope and maps errors. Any
   errors argument may be NULL. */

STARKCORE_API int STARKCORE_CALL starkcore_rest_get_page(const starkcore_client *client, const char *resource_name, const starkcore_json *query, starkcore_json **out_entities, char **out_cursor, starkcore_errors **errors);
/* One GET of a listing endpoint; out_cursor is NULL when the response carries none. */

STARKCORE_API int STARKCORE_CALL starkcore_rest_get_id(const starkcore_client *client, const char *resource_name, const char *id, const starkcore_json *query, starkcore_json **out_entity, starkcore_errors **errors);
/* GET {endpoint}/{id}, unwrapped by the singular envelope key. */

STARKCORE_API int STARKCORE_CALL starkcore_rest_get_content(const starkcore_client *client, const char *resource_name, const char *id, const char *sub_resource_name, const starkcore_json *query, unsigned char **out, size_t *out_len, starkcore_errors **errors);
/* GET {endpoint}/{id}/{sub_resource_name} returning raw bytes: PDFs, QR code PNGs. */

STARKCORE_API int STARKCORE_CALL starkcore_rest_get_sub_resource(const starkcore_client *client, const char *resource_name, const char *id, const char *sub_resource_name, const starkcore_json *query, starkcore_json **out_entity, starkcore_errors **errors);
/* GET {endpoint}/{id}/{sub_endpoint}, unwrapped by the SUB-resource's singular key. */

STARKCORE_API int STARKCORE_CALL starkcore_rest_get_sub_resources(const starkcore_client *client, const char *resource_name, const char *id, const char *sub_resource_name, const starkcore_json *query, starkcore_json **out_entities, starkcore_errors **errors);
/* Plural form of the above, unwrapped by the sub-resource's plural key. */

STARKCORE_API int STARKCORE_CALL starkcore_rest_post_multi(const starkcore_client *client, const char *resource_name, const starkcore_json *entities, const starkcore_json *query, starkcore_json **out_entities, starkcore_errors **errors);
/* POST {plural: [...]} to the endpoint; entities must be a JSON array. */

STARKCORE_API int STARKCORE_CALL starkcore_rest_post_single(const starkcore_client *client, const char *resource_name, const starkcore_json *entity, const starkcore_json *query, starkcore_json **out_entity, starkcore_errors **errors);
/* POST a BARE object, not wrapped under the plural key; response unwrapped by the singular key. */

STARKCORE_API int STARKCORE_CALL starkcore_rest_post_sub_resource(const starkcore_client *client, const char *resource_name, const char *id, const char *sub_resource_name, const starkcore_json *entity, starkcore_json **out_entity, starkcore_errors **errors);
/* POST {endpoint}/{id}/{sub_endpoint} with a bare object; no query string, as in rest.py. */

STARKCORE_API int STARKCORE_CALL starkcore_rest_put_multi(const starkcore_client *client, const char *resource_name, const starkcore_json *entities, const starkcore_json *query, starkcore_json **out_entities, starkcore_errors **errors);
/* PUT {plural: [...]} to the endpoint. */

STARKCORE_API int STARKCORE_CALL starkcore_rest_patch_id(const starkcore_client *client, const char *resource_name, const char *id, const starkcore_json *payload, const starkcore_json *query, starkcore_json **out_entity, starkcore_errors **errors);
/* PATCH {endpoint}/{id}; payload is api-cast here: keys camelCased, null-valued keys dropped. */

STARKCORE_API int STARKCORE_CALL starkcore_rest_delete_id(const starkcore_client *client, const char *resource_name, const char *id, const starkcore_json *query, starkcore_json **out_entity, starkcore_errors **errors);
/* DELETE {endpoint}/{id}; returns the cancelled entity. */

/* ---------------------------------------------- pagination (cursor) */

STARKCORE_API int STARKCORE_CALL starkcore_stream_new(const starkcore_client *client, const char *resource_name, const starkcore_json *query, int limit, starkcore_stream **out);
/* Cursor-paged iterator over a listing endpoint, exactly as rest.py get_stream: limit <= 0
   means every page until the cursor runs out; otherwise the per-page limit is min(limit, 100)
   and the remaining limit is decremented by 100 per page (rest.py:23-47). A "limit" key
   inside query overrides the seeded one, as the python **query merge does. */

STARKCORE_API int STARKCORE_CALL starkcore_stream_next(starkcore_stream *stream, const starkcore_json **out_entity, starkcore_errors **errors);
/* Next entity, fetching the next page when needed. Sets *out_entity to NULL and returns
   OK when the stream is exhausted. The entity is borrowed and valid until the next call. */

STARKCORE_API const char * STARKCORE_CALL starkcore_stream_cursor(const starkcore_stream *stream);
/* Cursor that would fetch the next page, so a host can checkpoint and resume. Borrowed. */

STARKCORE_API void STARKCORE_CALL starkcore_stream_free(starkcore_stream *stream);
/* Releases the iterator and its current page. */

/* --------------------------------------------------------------- parse */
/* Inbound direction: webhook and event signature verification (parse.py). */

STARKCORE_API int STARKCORE_CALL starkcore_parse_verify(const starkcore_client *client, const char *content, size_t content_len, const char *signature_base64, starkcore_errors **errors);
/* Fetches and caches Stark's public key, verifies content; on failure re-verifies against
   the JSON re-serialized with sorted keys in python's default format, then fetches the list
   exactly once and repeats both checks against every key in it, up to 10 (parse.py:17-57). Only
   the newest key is cached, so an older key verifies only while /public-key lists it.
   ERROR_SIGNATURE when all fail. */

STARKCORE_API int STARKCORE_CALL starkcore_parse_and_verify(const starkcore_client *client, const char *content, size_t content_len, const char *signature_base64, const char *key, starkcore_json **out, starkcore_errors **errors);
/* Verifies, then parses; when key is non-NULL (the SDKs pass "event") the envelope is
   unwrapped before the JSON is handed back. */

STARKCORE_API int STARKCORE_CALL starkcore_parse_public_key(const starkcore_client *client, int refresh, char **out_pem, starkcore_errors **errors);
/* The first (newest) of Stark's public keys, from the list GET /public-key?limit=10 returns,
   cached per client unless refresh is nonzero. MISSING_KEY when the list is empty. Exposed so a
   host can pre-warm or pin it. Writes the client's cache under its lock, so concurrent calls on
   one client are safe; see the threading contract above. */

STARKCORE_API int STARKCORE_CALL starkcore_parse_public_keys(const starkcore_client *client, int refresh, char ***out_pems, size_t *out_count, starkcore_errors **errors);
/* Without refresh and with a cached key: that newest key alone. Otherwise every key PEM of a
   fresh GET /public-key?limit=10, newest first (possibly zero), caching the newest. A private
   copy either way, released with starkcore_parse_public_keys_free; the out parameters are
   written only on success. Same cache and lock as starkcore_parse_public_key. */

STARKCORE_API void STARKCORE_CALL starkcore_parse_public_keys_free(char **pems, size_t count);
/* Frees the array and every PEM in it. NULL is fine. */

/* ------------------------------------------------------ api and casing */

STARKCORE_API int STARKCORE_CALL starkcore_api_endpoint(const char *resource_name, char **out);
/* "BoletoLog" to "boleto/log": kebab-case, then the -log and -attempt rewrites (api.py:57). */

STARKCORE_API int STARKCORE_CALL starkcore_api_last_name(const char *resource_name, char **out);
/* Singular JSON envelope key: "BoletoLog" to "log" (api.py:61). */

STARKCORE_API int STARKCORE_CALL starkcore_api_last_name_plural(const char *resource_name, char **out);
/* Plural envelope key with the -s / -ies / -ey rules (api.py:65-71). */

STARKCORE_API int STARKCORE_CALL starkcore_api_cast(const starkcore_json *json, starkcore_json **out);
/* Outbound cast: object keys camelCased recursively, null-valued keys dropped entirely
   (api.py:17-18). A new document; input untouched. */

STARKCORE_API int STARKCORE_CALL starkcore_api_uncast(const starkcore_json *json, starkcore_json **out);
/* Inbound cast: TOP-LEVEL keys snake_cased only, as from_api_json does (api.py:47). */

STARKCORE_API int STARKCORE_CALL starkcore_case_camel_to_snake(const char *string, char **out);
/* "workspaceId" to "workspace_id"; every non-initial capital or digit is a boundary, so
   "boletoV2" to "boleto_v_2" (case.py:4-8). */

STARKCORE_API int STARKCORE_CALL starkcore_case_snake_to_camel(const char *string, char **out);
/* "tax_id" to "taxId"; the first segment is kept verbatim, later segments are title-cased,
   so "tax_ID" also becomes "taxId" (case.py:11-13). */

STARKCORE_API int STARKCORE_CALL starkcore_case_camel_to_kebab(const char *string, char **out);
/* "BoletoLog" to "boleto-log", the basis of every endpoint (case.py:16-17). */

STARKCORE_API int STARKCORE_CALL starkcore_url_encode(const starkcore_json *query, char **out);
/* "" or "?k=v&k2=v2" exactly as url.py: api-cast, each "expand" item re-camelCased, lists
   comma-joined, booleans as "True"/"False", then percent-encoded with space as '+'. Only
   nulls are dropped, so 0 and false ARE sent. */

/* ------------------------------------------------- date and time helpers */

STARKCORE_API int STARKCORE_CALL starkcore_datetime_format(int year, int month, int day, int hour, int minute, int second, char **out);
/* "%Y-%m-%dT%H:%M:%S+00:00": second precision, literal offset, the wire datetime form (api.py:23). */

STARKCORE_API int STARKCORE_CALL starkcore_date_format(int year, int month, int day, char **out);
/* "%Y-%m-%d", the wire date form (api.py:26). */

STARKCORE_API int STARKCORE_CALL starkcore_datetime_parse(const char *string, int *year, int *month, int *day, int *hour, int *minute, int *second, int *out_has_time);
/* Accepts the three shapes checks.check_datetime_string accepts: a date, a datetime with
   microseconds, a datetime without - both only with the literal +00:00. *out_has_time is 0
   for a plain date. */

STARKCORE_API int STARKCORE_CALL starkcore_datetime_is_masked(const char *string);
/* Nonzero when the value contains '*', the server's redaction convention; such fields are
   treated as absent rather than as parse failures (checks.py:33). */

/* ---------------------------------------------------------------- json */
/* Thin, opaque wrapper: the underlying DOM never crosses the ABI. */

STARKCORE_API int STARKCORE_CALL starkcore_json_parse(const char *text, size_t text_len, starkcore_json **out);
/* Parses one document with a nesting limit, so untrusted input cannot exhaust the stack. */

STARKCORE_API int STARKCORE_CALL starkcore_json_print(const starkcore_json *json, char **out, size_t *out_len);
/* Compact, locale-independent serialization. For a request body, sign these exact bytes. */

STARKCORE_API int STARKCORE_CALL starkcore_json_new_object(starkcore_json **out);
/* Empty object, for building a payload or a query. */

STARKCORE_API int STARKCORE_CALL starkcore_json_new_array(starkcore_json **out);
/* Empty array, for a post_multi payload. */

STARKCORE_API int STARKCORE_CALL starkcore_json_type(const starkcore_json *json);
/* STARKCORE_JSON_* of a node. */

STARKCORE_API int STARKCORE_CALL starkcore_json_size(const starkcore_json *json);
/* Member or element count; 0 for scalars. */

STARKCORE_API const starkcore_json * STARKCORE_CALL starkcore_json_get(const starkcore_json *json, const char *key);
/* Object member by key, or NULL. Borrowed, valid while the document lives. */

STARKCORE_API const starkcore_json * STARKCORE_CALL starkcore_json_at(const starkcore_json *json, int index);
/* Array element or object member by position, or NULL. Borrowed. */

STARKCORE_API const char * STARKCORE_CALL starkcore_json_key_at(const starkcore_json *json, int index);
/* Object member name by position, for iteration. Borrowed. */

STARKCORE_API const char * STARKCORE_CALL starkcore_json_string(const starkcore_json *json);
/* String value, or NULL when the node is not a string. Borrowed. */

STARKCORE_API int STARKCORE_CALL starkcore_json_number(const starkcore_json *json, double *out);
/* Numeric value as a double: exact for integers below 2^53, which covers any amount in cents. */

STARKCORE_API int STARKCORE_CALL starkcore_json_bool(const starkcore_json *json, int *out);
/* Boolean value; error when the node is not true or false. */

STARKCORE_API int STARKCORE_CALL starkcore_json_set_string(starkcore_json *object, const char *key, const char *value);
/* Sets or replaces a string member; a NULL value sets JSON null, which api_cast then drops. */

STARKCORE_API int STARKCORE_CALL starkcore_json_set_number(starkcore_json *object, const char *key, double value);
/* Sets or replaces a numeric member; printed locale-independently, integers as integers. */

STARKCORE_API int STARKCORE_CALL starkcore_json_set_bool(starkcore_json *object, const char *key, int value);
/* Sets or replaces a boolean member. */

STARKCORE_API int STARKCORE_CALL starkcore_json_set_null(starkcore_json *object, const char *key);
/* Sets a member to null; dropped from the payload by the api cast, as python drops None. */

STARKCORE_API int STARKCORE_CALL starkcore_json_set_json(starkcore_json *object, const char *key, starkcore_json *value);
/* Sets or replaces a member with a nested document; TAKES OWNERSHIP of value. */

STARKCORE_API int STARKCORE_CALL starkcore_json_append(starkcore_json *array, starkcore_json *value);
/* Appends to an array; TAKES OWNERSHIP of value, on failure as well as on success, so one
   error handler serves this and starkcore_json_set_json alike. The single exception is
   value == array, which is refused and left alone because the caller still owns it. */

STARKCORE_API int STARKCORE_CALL starkcore_json_clone(const starkcore_json *json, starkcore_json **out);
/* Deep copy, so a borrowed stream entity can outlive its page. */

STARKCORE_API void STARKCORE_CALL starkcore_json_free(starkcore_json *json);
/* Releases a document you own. Never call it on a borrowed node. */

#ifdef __cplusplus
}
#endif

#endif /* STARKCORE_H */
