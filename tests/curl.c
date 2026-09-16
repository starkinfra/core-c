/*
 * The bundled libcurl transport, linked and actually run.
 *
 * CI built transport/curl.c and never linked or ran it, which is how L7 - both
 * curl_slist_append calls assigning straight into the list, so an allocation
 * failure dropped every Access-* header and sent the request anyway - reached
 * review. Nothing here needs the network: a loopback listener on an
 * OS-allocated port plays the API for one request and reports back what arrived
 * on the wire, which is the only way to see the headers the transport built.
 */

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "starkcore.h"

static int passed;
static int failed;

static void check(const char *name, int ok, const char *detail)
{
    if (ok) {
        passed++;
        printf("  ok   %s\n", name);
        return;
    }
    failed++;
    printf("  FAIL %s\n", name);
    if (detail != NULL && detail[0] != '\0') {
        printf("       %s\n", detail);
    }
}

typedef struct {
    int listener;
    char request[8192];
    size_t requestLength;
} Server;

/* Reads one request, replies with a fixed 200, closes. No keep-alive, no
   chunking: the point is the bytes libcurl sent, not HTTP coverage. */
static void *serve(void *argument)
{
    Server *server = (Server *)argument;
    static const char reply[] =
        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 26\r\n"
        "X-Stark-Probe: yes\r\n\r\n{\"transfer\": {\"id\": \"1\"}}\n";
    int connection = accept(server->listener, NULL, NULL);
    ssize_t count;

    if (connection < 0) {
        return NULL;
    }
    count = recv(connection, server->request, sizeof(server->request) - 1, 0);
    if (count > 0) {
        server->requestLength = (size_t)count;
        server->request[count] = '\0';
    }
    (void)send(connection, reply, sizeof(reply) - 1, 0);
    close(connection);
    return NULL;
}

int main(void)
{
    Server server;
    struct sockaddr_in address;
    socklen_t addressLength = sizeof(address);
    pthread_t thread;
    starkcore_headers *headers = NULL;
    starkcore_response *response = NULL;
    char url[128];
    int status;
    static const char body[] = "{\"amount\": 100, \"name\": \"Jon\"}";

    setvbuf(stdout, NULL, _IONBF, 0);
    memset(&server, 0, sizeof(server));
    server.listener = socket(AF_INET, SOCK_STREAM, 0);
    if (server.listener < 0) {
        printf("could not open a loopback socket\n");
        return 1;
    }
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    if (bind(server.listener, (struct sockaddr *)&address, sizeof(address)) != 0
        || listen(server.listener, 1) != 0
        || getsockname(server.listener, (struct sockaddr *)&address, &addressLength) != 0) {
        printf("could not bind a loopback listener\n");
        close(server.listener);
        return 1;
    }
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/v2/transfer", (int)ntohs(address.sin_port));

    if (pthread_create(&thread, NULL, serve, &server) != 0) {
        printf("could not start the loopback server\n");
        close(server.listener);
        return 1;
    }

    printf("The bundled libcurl transport against a loopback server (L7, L11)\n");
    starkcore_headers_new(&headers);
    starkcore_headers_set(headers, "Access-Id", "project/5656565656565656");
    starkcore_headers_set(headers, "Access-Time", "1700000000.123456");
    starkcore_headers_set(headers, "Access-Signature", "MEQCIBymD2BokJD+2i8a");
    starkcore_headers_set(headers, "User-Agent", "Python-3.12.14-SDK-bank-2.35.0");
    starkcore_headers_set(headers, "Accept-Language", "en-US");

    status = starkcore_transport_curl(NULL, STARKCORE_METHOD_POST, url, headers,
                                      body, sizeof(body) - 1, 15, &response);
    pthread_join(thread, NULL);
    close(server.listener);

    check("the transport reported success", status == STARKCORE_OK, starkcore_strerror(status));
    check("it reached the server at all", server.requestLength > 0, NULL);

    /* the headers L7 silently dropped */
    check("Access-Id reached the wire",
          strstr(server.request, "Access-Id: project/5656565656565656") != NULL, server.request);
    check("Access-Time reached the wire",
          strstr(server.request, "Access-Time: 1700000000.123456") != NULL, NULL);
    check("Access-Signature reached the wire",
          strstr(server.request, "Access-Signature: MEQCIBymD2BokJD+2i8a") != NULL, NULL);
    check("so did User-Agent and Accept-Language",
          strstr(server.request, "User-Agent: Python-3.12.14-SDK-bank-2.35.0") != NULL
          && strstr(server.request, "Accept-Language: en-US") != NULL, NULL);

    /* the signed bytes, verbatim, and the two headers libcurl would add on its own */
    check("the signed body was written verbatim", strstr(server.request, body) != NULL, NULL);
    check("Content-Type is application/json, not a form type",
          strstr(server.request, "Content-Type: application/json") != NULL
          && strstr(server.request, "application/x-www-form-urlencoded") == NULL, NULL);
    check("no Expect: 100-continue was added", strstr(server.request, "Expect:") == NULL, NULL);
    check("the method was POST", strncmp(server.request, "POST ", 5) == 0, NULL);

    if (response != NULL) {
        size_t contentLength = 0;
        const unsigned char *content = starkcore_response_content(response, &contentLength);
        check("the response status, body and headers came back",
              starkcore_response_status(response) == 200 && content != NULL && contentLength > 0
              && starkcore_response_check(response, NULL) == STARKCORE_OK, NULL);
        check("response headers were recorded case-insensitively",
              starkcore_response_header(response, "x-stark-probe") != NULL, NULL);
        starkcore_response_free(response);
    }
    starkcore_headers_free(headers);

    printf("\n------------------------------------------------------------\n");
    if (failed == 0) {
        printf("%d/%d passed\n", passed, passed);
        return 0;
    }
    printf("%d failed out of %d\n", failed, passed + failed);
    return 1;
}
