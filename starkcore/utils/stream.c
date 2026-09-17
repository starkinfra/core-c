/*
 * rest.py get_stream, reproduced step for step:
 *
 *   limit_query = {"limit": min(limit, 100) if limit else limit}
 *   limit_query.update(query)          # a caller's "limit" wins for page one
 *   loop:
 *     page(limit_query); yield each
 *     if limit: limit -= 100; limit_query["limit"] = min(limit, 100)
 *     limit_query["cursor"] = cursor
 *     if not cursor or (limit is not None and limit <= 0): break
 *
 * The flat -100 per page is what the reference does, so it is what this does.
 */

#include <stdlib.h>
#include <string.h>
#include "../internal.h"

static int smallerOf(int left, int right)
{
    return left < right ? left : right;
}

int starkcore_stream_new(const starkcore_client *client, const char *resource_name, const starkcore_json *query, int limit,
                         starkcore_stream **out)
{
    starkcore_stream *stream;
    int status;

    if (client == NULL || resource_name == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    stream = (starkcore_stream *)calloc(1, sizeof(*stream));
    if (stream == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    stream->client = client;
    stream->resourceName = starkcoreStrdup(resource_name);
    stream->hasLimit = limit > 0;
    stream->limit = limit;
    if (stream->resourceName == NULL) {
        starkcore_stream_free(stream);
        return STARKCORE_ERROR_MEMORY;
    }
    status = starkcore_json_new_object(&stream->query);
    if (status == STARKCORE_OK && stream->hasLimit) {
        status = starkcore_json_set_number(stream->query, "limit", smallerOf(limit, 100));
    }
    /* limit_query.update(query): the caller's keys override, in the caller's order */
    if (status == STARKCORE_OK && query != NULL) {
        const cJSON *member;
        cJSON_ArrayForEach(member, STARKCORE_TO_CONST_CJSON(query)) {
            cJSON *copy = cJSON_Duplicate(member, 1);
            if (copy == NULL) {
                status = STARKCORE_ERROR_MEMORY;
                break;
            }
            status = starkcore_json_set_json(stream->query, member->string, STARKCORE_FROM_CJSON(copy));
            if (status != STARKCORE_OK) {
                break;
            }
        }
    }
    if (status != STARKCORE_OK) {
        starkcore_stream_free(stream);
        return status;
    }
    *out = stream;
    return STARKCORE_OK;
}

static int fetchPage(starkcore_stream *stream, starkcore_errors **errors)
{
    char *cursor = NULL;
    int status;

    starkcore_json_free(stream->page);
    stream->page = NULL;
    stream->index = 0;

    status = starkcore_rest_get_page(stream->client, stream->resourceName, stream->query, &stream->page, &cursor, errors);
    if (status != STARKCORE_OK) {
        stream->finished = 1;
        return status;
    }
    stream->fetchedOnce = 1;
    /* rest.py:46 is "if not cursor", and "" is falsy in python: an empty cursor
       ends the stream exactly as a missing one does. Treating it as a real
       cursor re-requested the same page forever, driven by the server's reply. */
    if (cursor != NULL && cursor[0] == '\0') {
        free(cursor);
        cursor = NULL;
    }

    if (stream->hasLimit && stream->limit > 0) {
        stream->limit -= 100;
        starkcore_json_set_number(stream->query, "limit", smallerOf(stream->limit, 100));
    }
    free(stream->cursor);
    stream->cursor = cursor;
    if (cursor == NULL) {
        starkcore_json_set_null(stream->query, "cursor");
    } else {
        starkcore_json_set_string(stream->query, "cursor", cursor);
    }
    if (cursor == NULL || (stream->hasLimit && stream->limit <= 0)) {
        stream->finished = 1;
    }
    return STARKCORE_OK;
}

int starkcore_stream_next(starkcore_stream *stream, const starkcore_json **out_entity, starkcore_errors **errors)
{
    if (stream == NULL || out_entity == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    *out_entity = NULL;
    for (;;) {
        if (stream->page != NULL && stream->index < starkcore_json_size(stream->page)) {
            *out_entity = starkcore_json_at(stream->page, stream->index);
            stream->index++;
            return STARKCORE_OK;
        }
        if (stream->fetchedOnce && stream->finished) {
            return STARKCORE_OK;
        }
        {
            int status = fetchPage(stream, errors);
            if (status != STARKCORE_OK) {
                return status;
            }
        }
    }
}

const char *starkcore_stream_cursor(const starkcore_stream *stream)
{
    return stream == NULL ? NULL : stream->cursor;
}

void starkcore_stream_free(starkcore_stream *stream)
{
    if (stream == NULL) {
        return;
    }
    free(stream->resourceName);
    free(stream->cursor);
    starkcore_json_free(stream->query);
    starkcore_json_free(stream->page);
    free(stream);
}
