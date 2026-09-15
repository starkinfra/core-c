/*
 * The opaque JSON wrapper over vendored cJSON, and the one place the library
 * prints JSON the way python's json.dumps(..., sort_keys=True) does.
 *
 * That printer exists for parse._is_signature_valid: when a webhook body does
 * not verify as received, python re-serializes it with sorted keys and tries
 * again. Matching that byte for byte means reproducing python's int/float
 * split and float repr, which cJSON's double-based DOM cannot carry - large
 * integers lose digits and 100.0 becomes 100. So this printer tokenizes the
 * original text itself, after cJSON has already accepted the same bytes.
 */

#include <stdlib.h>
#include <string.h>
#include "../internal.h"

#define NESTING_LIMIT 64

/* ------------------------------------------------------------ wrapper */

int starkcore_json_parse(const char *text, size_t text_len, starkcore_json **out)
{
    cJSON *node;
    if (text == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    node = cJSON_ParseWithLength(text, text_len);
    if (node == NULL) {
        return STARKCORE_ERROR_ENCODING;
    }
    *out = STARKCORE_FROM_CJSON(node);
    return STARKCORE_OK;
}

int starkcore_json_print(const starkcore_json *json, char **out, size_t *out_len)
{
    char *printed;
    char *copy;
    if (json == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    printed = cJSON_PrintUnformatted(STARKCORE_TO_CONST_CJSON(json));
    if (printed == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    copy = starkcoreStrdup(printed);
    cJSON_free(printed);
    if (copy == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    *out = copy;
    if (out_len != NULL) {
        *out_len = strlen(copy);
    }
    return STARKCORE_OK;
}

int starkcore_json_new_object(starkcore_json **out)
{
    cJSON *node;
    if (out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    node = cJSON_CreateObject();
    if (node == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    *out = STARKCORE_FROM_CJSON(node);
    return STARKCORE_OK;
}

int starkcore_json_new_array(starkcore_json **out)
{
    cJSON *node;
    if (out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    node = cJSON_CreateArray();
    if (node == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    *out = STARKCORE_FROM_CJSON(node);
    return STARKCORE_OK;
}

int starkcore_json_type(const starkcore_json *json)
{
    const cJSON *node = STARKCORE_TO_CONST_CJSON(json);
    if (node == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (cJSON_IsObject(node)) { return STARKCORE_JSON_OBJECT; }
    if (cJSON_IsArray(node)) { return STARKCORE_JSON_ARRAY; }
    if (cJSON_IsString(node)) { return STARKCORE_JSON_STRING; }
    if (cJSON_IsNumber(node)) { return STARKCORE_JSON_NUMBER; }
    if (cJSON_IsTrue(node)) { return STARKCORE_JSON_TRUE; }
    if (cJSON_IsFalse(node)) { return STARKCORE_JSON_FALSE; }
    return STARKCORE_JSON_NULL;
}

int starkcore_json_size(const starkcore_json *json)
{
    const cJSON *node = STARKCORE_TO_CONST_CJSON(json);
    if (node == NULL || !(cJSON_IsObject(node) || cJSON_IsArray(node))) {
        return 0;
    }
    return cJSON_GetArraySize(node);
}

const starkcore_json *starkcore_json_get(const starkcore_json *json, const char *key)
{
    if (json == NULL || key == NULL) {
        return NULL;
    }
    return STARKCORE_FROM_CJSON(cJSON_GetObjectItemCaseSensitive(STARKCORE_TO_CONST_CJSON(json), key));
}

const starkcore_json *starkcore_json_at(const starkcore_json *json, int index)
{
    if (json == NULL || index < 0) {
        return NULL;
    }
    return STARKCORE_FROM_CJSON(cJSON_GetArrayItem(STARKCORE_TO_CONST_CJSON(json), index));
}

const char *starkcore_json_key_at(const starkcore_json *json, int index)
{
    const cJSON *member;
    if (json == NULL || index < 0 || !cJSON_IsObject(STARKCORE_TO_CONST_CJSON(json))) {
        return NULL;
    }
    member = cJSON_GetArrayItem(STARKCORE_TO_CONST_CJSON(json), index);
    return member == NULL ? NULL : member->string;
}

const char *starkcore_json_string(const starkcore_json *json)
{
    const cJSON *node = STARKCORE_TO_CONST_CJSON(json);
    if (node == NULL || !cJSON_IsString(node)) {
        return NULL;
    }
    return node->valuestring;
}

int starkcore_json_number(const starkcore_json *json, double *out)
{
    const cJSON *node = STARKCORE_TO_CONST_CJSON(json);
    if (node == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (!cJSON_IsNumber(node)) {
        return STARKCORE_ERROR_ENCODING;
    }
    *out = node->valuedouble;
    return STARKCORE_OK;
}

int starkcore_json_bool(const starkcore_json *json, int *out)
{
    const cJSON *node = STARKCORE_TO_CONST_CJSON(json);
    if (node == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (cJSON_IsTrue(node)) { *out = 1; return STARKCORE_OK; }
    if (cJSON_IsFalse(node)) { *out = 0; return STARKCORE_OK; }
    return STARKCORE_ERROR_ENCODING;
}

/* set-or-replace keeps the member's position, as assigning a dict key does */
static int setMember(starkcore_json *object, const char *key, cJSON *value)
{
    cJSON *node = STARKCORE_TO_CJSON(object);
    if (node == NULL || key == NULL || value == NULL || !cJSON_IsObject(node)) {
        cJSON_Delete(value);
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (cJSON_GetObjectItemCaseSensitive(node, key) != NULL) {
        if (!cJSON_ReplaceItemInObjectCaseSensitive(node, key, value)) {
            cJSON_Delete(value);
            return STARKCORE_ERROR_MEMORY;
        }
        return STARKCORE_OK;
    }
    if (!cJSON_AddItemToObject(node, key, value)) {
        cJSON_Delete(value);
        return STARKCORE_ERROR_MEMORY;
    }
    return STARKCORE_OK;
}

int starkcore_json_set_string(starkcore_json *object, const char *key, const char *value)
{
    cJSON *node = value == NULL ? cJSON_CreateNull() : cJSON_CreateString(value);
    if (node == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    return setMember(object, key, node);
}

int starkcore_json_set_number(starkcore_json *object, const char *key, double value)
{
    cJSON *node = cJSON_CreateNumber(value);
    if (node == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    return setMember(object, key, node);
}

int starkcore_json_set_bool(starkcore_json *object, const char *key, int value)
{
    cJSON *node = cJSON_CreateBool(value != 0);
    if (node == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    return setMember(object, key, node);
}

int starkcore_json_set_null(starkcore_json *object, const char *key)
{
    cJSON *node = cJSON_CreateNull();
    if (node == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    return setMember(object, key, node);
}

int starkcore_json_set_json(starkcore_json *object, const char *key, starkcore_json *value)
{
    if (value == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    return setMember(object, key, STARKCORE_TO_CJSON(value));
}

int starkcore_json_append(starkcore_json *array, starkcore_json *value)
{
    cJSON *node = STARKCORE_TO_CJSON(array);
    if (node == NULL || value == NULL || !cJSON_IsArray(node)) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (!cJSON_AddItemToArray(node, STARKCORE_TO_CJSON(value))) {
        return STARKCORE_ERROR_MEMORY;
    }
    return STARKCORE_OK;
}

int starkcore_json_clone(const starkcore_json *json, starkcore_json **out)
{
    cJSON *copy;
    if (json == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    copy = cJSON_Duplicate(STARKCORE_TO_CONST_CJSON(json), 1);
    if (copy == NULL) {
        return STARKCORE_ERROR_MEMORY;
    }
    *out = STARKCORE_FROM_CJSON(copy);
    return STARKCORE_OK;
}

void starkcore_json_free(starkcore_json *json)
{
    cJSON_Delete(STARKCORE_TO_CJSON(json));
}

/* python's `if payload`: None, {} and [] are all falsy */
int starkcoreJsonIsFalsy(const starkcore_json *json)
{
    const cJSON *node = STARKCORE_TO_CONST_CJSON(json);
    if (node == NULL || cJSON_IsNull(node) || cJSON_IsFalse(node)) {
        return 1;
    }
    if ((cJSON_IsObject(node) || cJSON_IsArray(node)) && cJSON_GetArraySize(node) == 0) {
        return 1;
    }
    if (cJSON_IsNumber(node) && node->valuedouble == 0) {
        return 1;
    }
    if (cJSON_IsString(node) && node->valuestring[0] == '\0') {
        return 1;
    }
    return 0;
}

/* --------------------------------------- python json.dumps(sort_keys=True) */

typedef struct {
    const char *text;
    size_t length;
    size_t position;
} Reader;

typedef struct {
    char *key;       /* decoded */
    size_t start;    /* value token span in the original text */
    size_t end;
} Member;

static int emit(Reader *reader, char **out, size_t *length, size_t *capacity, int depth);

static void skipSpace(Reader *reader)
{
    while (reader->position < reader->length) {
        char character = reader->text[reader->position];
        if (character != ' ' && character != '\t' && character != '\n' && character != '\r') {
            return;
        }
        reader->position++;
    }
}

static int hexValue(char character)
{
    if (character >= '0' && character <= '9') { return character - '0'; }
    if (character >= 'a' && character <= 'f') { return character - 'a' + 10; }
    if (character >= 'A' && character <= 'F') { return character - 'A' + 10; }
    return -1;
}

static int appendUtf8(char **out, size_t *length, size_t *capacity, unsigned int codePoint)
{
    char bytes[4];
    size_t count;
    if (codePoint < 0x80) {
        bytes[0] = (char)codePoint;
        count = 1;
    } else if (codePoint < 0x800) {
        bytes[0] = (char)(0xc0 | (codePoint >> 6));
        bytes[1] = (char)(0x80 | (codePoint & 0x3f));
        count = 2;
    } else if (codePoint < 0x10000) {
        bytes[0] = (char)(0xe0 | (codePoint >> 12));
        bytes[1] = (char)(0x80 | ((codePoint >> 6) & 0x3f));
        bytes[2] = (char)(0x80 | (codePoint & 0x3f));
        count = 3;
    } else {
        bytes[0] = (char)(0xf0 | (codePoint >> 18));
        bytes[1] = (char)(0x80 | ((codePoint >> 12) & 0x3f));
        bytes[2] = (char)(0x80 | ((codePoint >> 6) & 0x3f));
        bytes[3] = (char)(0x80 | (codePoint & 0x3f));
        count = 4;
    }
    return starkcoreAppend(out, length, capacity, bytes, count);
}

/* JSON string token at reader->position (on the opening quote) to decoded UTF-8 */
static int decodeString(Reader *reader, char **out, size_t *outLength)
{
    size_t capacity = 0;
    size_t length = 0;
    char *buffer = NULL;

    if (reader->position >= reader->length || reader->text[reader->position] != '"') {
        return STARKCORE_ERROR_ENCODING;
    }
    reader->position++;
    while (reader->position < reader->length) {
        char character = reader->text[reader->position++];
        int status;
        if (character == '"') {
            if (buffer == NULL) {
                buffer = starkcoreStrdup("");
                if (buffer == NULL) { return STARKCORE_ERROR_MEMORY; }
            }
            *out = buffer;
            *outLength = length;
            return STARKCORE_OK;
        }
        if (character != '\\') {
            status = starkcoreAppend(&buffer, &length, &capacity, &character, 1);
            if (status != STARKCORE_OK) { free(buffer); return status; }
            continue;
        }
        if (reader->position >= reader->length) {
            break;
        }
        character = reader->text[reader->position++];
        switch (character) {
        case '"': case '\\': case '/':
            status = starkcoreAppend(&buffer, &length, &capacity, &character, 1); break;
        case 'b': status = starkcoreAppend(&buffer, &length, &capacity, "\b", 1); break;
        case 'f': status = starkcoreAppend(&buffer, &length, &capacity, "\f", 1); break;
        case 'n': status = starkcoreAppend(&buffer, &length, &capacity, "\n", 1); break;
        case 'r': status = starkcoreAppend(&buffer, &length, &capacity, "\r", 1); break;
        case 't': status = starkcoreAppend(&buffer, &length, &capacity, "\t", 1); break;
        case 'u': {
            unsigned int codePoint = 0;
            int digit;
            if (reader->position + 4 > reader->length) { free(buffer); return STARKCORE_ERROR_ENCODING; }
            for (digit = 0; digit < 4; digit++) {
                int value = hexValue(reader->text[reader->position++]);
                if (value < 0) { free(buffer); return STARKCORE_ERROR_ENCODING; }
                codePoint = (codePoint << 4) | (unsigned int)value;
            }
            /* surrogate pair */
            if (codePoint >= 0xd800 && codePoint <= 0xdbff && reader->position + 6 <= reader->length
                && reader->text[reader->position] == '\\' && reader->text[reader->position + 1] == 'u') {
                unsigned int low = 0;
                reader->position += 2;
                for (digit = 0; digit < 4; digit++) {
                    int value = hexValue(reader->text[reader->position++]);
                    if (value < 0) { free(buffer); return STARKCORE_ERROR_ENCODING; }
                    low = (low << 4) | (unsigned int)value;
                }
                codePoint = 0x10000 + ((codePoint - 0xd800) << 10) + (low - 0xdc00);
            }
            status = appendUtf8(&buffer, &length, &capacity, codePoint);
            break;
        }
        default:
            free(buffer);
            return STARKCORE_ERROR_ENCODING;
        }
        if (status != STARKCORE_OK) { free(buffer); return status; }
    }
    free(buffer);
    return STARKCORE_ERROR_ENCODING;
}

/* python json.dumps of a str with ensure_ascii=True */
static int emitPythonString(const char *text, size_t textLength, char **out, size_t *length, size_t *capacity)
{
    static const char hex[] = "0123456789abcdef";
    size_t index = 0;
    int status = starkcoreAppend(out, length, capacity, "\"", 1);
    if (status != STARKCORE_OK) { return status; }
    while (index < textLength) {
        unsigned char byte = (unsigned char)text[index];
        unsigned int codePoint;
        size_t width;
        if (byte < 0x80) {
            codePoint = byte;
            width = 1;
        } else if ((byte & 0xe0) == 0xc0 && index + 1 < textLength) {
            codePoint = ((unsigned int)(byte & 0x1f) << 6) | (unsigned int)((unsigned char)text[index + 1] & 0x3f);
            width = 2;
        } else if ((byte & 0xf0) == 0xe0 && index + 2 < textLength) {
            codePoint = ((unsigned int)(byte & 0x0f) << 12) | ((unsigned int)((unsigned char)text[index + 1] & 0x3f) << 6)
                      | (unsigned int)((unsigned char)text[index + 2] & 0x3f);
            width = 3;
        } else if ((byte & 0xf8) == 0xf0 && index + 3 < textLength) {
            codePoint = ((unsigned int)(byte & 0x07) << 18) | ((unsigned int)((unsigned char)text[index + 1] & 0x3f) << 12)
                      | ((unsigned int)((unsigned char)text[index + 2] & 0x3f) << 6) | (unsigned int)((unsigned char)text[index + 3] & 0x3f);
            width = 4;
        } else {
            return STARKCORE_ERROR_ENCODING;
        }
        index += width;
        if (codePoint == '"') { status = starkcoreAppend(out, length, capacity, "\\\"", 2); }
        else if (codePoint == '\\') { status = starkcoreAppend(out, length, capacity, "\\\\", 2); }
        else if (codePoint == '\n') { status = starkcoreAppend(out, length, capacity, "\\n", 2); }
        else if (codePoint == '\r') { status = starkcoreAppend(out, length, capacity, "\\r", 2); }
        else if (codePoint == '\t') { status = starkcoreAppend(out, length, capacity, "\\t", 2); }
        else if (codePoint == '\b') { status = starkcoreAppend(out, length, capacity, "\\b", 2); }
        else if (codePoint == '\f') { status = starkcoreAppend(out, length, capacity, "\\f", 2); }
        else if (codePoint < 0x20 || (codePoint > 0x7e && codePoint < 0x10000)) {
            char escaped[6];
            escaped[0] = '\\'; escaped[1] = 'u';
            escaped[2] = hex[(codePoint >> 12) & 0xf]; escaped[3] = hex[(codePoint >> 8) & 0xf];
            escaped[4] = hex[(codePoint >> 4) & 0xf]; escaped[5] = hex[codePoint & 0xf];
            if (codePoint == 0x7f) {
                char raw = (char)0x7f;
                status = starkcoreAppend(out, length, capacity, &raw, 1);
            } else {
                status = starkcoreAppend(out, length, capacity, escaped, 6);
            }
        } else if (codePoint >= 0x10000) {
            unsigned int offset = codePoint - 0x10000;
            unsigned int high = 0xd800 + (offset >> 10);
            unsigned int low = 0xdc00 + (offset & 0x3ff);
            char escaped[12];
            escaped[0] = '\\'; escaped[1] = 'u';
            escaped[2] = hex[(high >> 12) & 0xf]; escaped[3] = hex[(high >> 8) & 0xf];
            escaped[4] = hex[(high >> 4) & 0xf]; escaped[5] = hex[high & 0xf];
            escaped[6] = '\\'; escaped[7] = 'u';
            escaped[8] = hex[(low >> 12) & 0xf]; escaped[9] = hex[(low >> 8) & 0xf];
            escaped[10] = hex[(low >> 4) & 0xf]; escaped[11] = hex[low & 0xf];
            status = starkcoreAppend(out, length, capacity, escaped, 12);
        } else {
            char raw = (char)codePoint;
            status = starkcoreAppend(out, length, capacity, &raw, 1);
        }
        if (status != STARKCORE_OK) { return status; }
    }
    return starkcoreAppend(out, length, capacity, "\"", 1);
}

/* Advance past one value without emitting; returns its span. */
static int skipValue(Reader *reader, int depth)
{
    skipSpace(reader);
    if (reader->position >= reader->length || depth > NESTING_LIMIT) {
        return STARKCORE_ERROR_ENCODING;
    }
    {
        char character = reader->text[reader->position];
        if (character == '"') {
            char *decoded = NULL;
            size_t decodedLength = 0;
            int status = decodeString(reader, &decoded, &decodedLength);
            free(decoded);
            return status;
        }
        if (character == '{' || character == '[') {
            char close = character == '{' ? '}' : ']';
            reader->position++;
            skipSpace(reader);
            if (reader->position < reader->length && reader->text[reader->position] == close) {
                reader->position++;
                return STARKCORE_OK;
            }
            for (;;) {
                int status;
                if (character == '{') {
                    char *key = NULL;
                    size_t keyLength = 0;
                    skipSpace(reader);
                    status = decodeString(reader, &key, &keyLength);
                    free(key);
                    if (status != STARKCORE_OK) { return status; }
                    skipSpace(reader);
                    if (reader->position >= reader->length || reader->text[reader->position] != ':') { return STARKCORE_ERROR_ENCODING; }
                    reader->position++;
                }
                status = skipValue(reader, depth + 1);
                if (status != STARKCORE_OK) { return status; }
                skipSpace(reader);
                if (reader->position >= reader->length) { return STARKCORE_ERROR_ENCODING; }
                if (reader->text[reader->position] == ',') { reader->position++; continue; }
                if (reader->text[reader->position] == close) { reader->position++; return STARKCORE_OK; }
                return STARKCORE_ERROR_ENCODING;
            }
        }
        /* literal or number: runs until a delimiter */
        while (reader->position < reader->length) {
            character = reader->text[reader->position];
            if (character == ',' || character == '}' || character == ']' || character == ' '
                || character == '\t' || character == '\n' || character == '\r') {
                break;
            }
            reader->position++;
        }
        return STARKCORE_OK;
    }
}

static int compareMembers(const void *left, const void *right)
{
    return strcmp(((const Member *)left)->key, ((const Member *)right)->key);
}

static int emitNumber(const char *token, size_t tokenLength, char **out, size_t *length, size_t *capacity)
{
    size_t index;
    int isFloat = 0;
    for (index = 0; index < tokenLength; index++) {
        if (token[index] == '.' || token[index] == 'e' || token[index] == 'E') {
            isFloat = 1;
            break;
        }
    }
    if (!isFloat) {
        /* python int: emitted verbatim, except that int("-0") is 0 */
        if (tokenLength == 2 && token[0] == '-' && token[1] == '0') {
            return starkcoreAppend(out, length, capacity, "0", 1);
        }
        return starkcoreAppend(out, length, capacity, token, tokenLength);
    }
    {
        char copy[64];
        char formatted[64];
        double value;
        if (tokenLength >= sizeof(copy)) {
            return STARKCORE_ERROR_ENCODING;
        }
        memcpy(copy, token, tokenLength);
        copy[tokenLength] = '\0';
        value = strtod(copy, NULL);
        if (starkcoreFormatNumberPython(value, formatted, sizeof(formatted)) != STARKCORE_OK) {
            return STARKCORE_ERROR_INTERNAL;
        }
        return starkcoreAppendString(out, length, capacity, formatted);
    }
}

static int emit(Reader *reader, char **out, size_t *length, size_t *capacity, int depth)
{
    char character;
    skipSpace(reader);
    if (reader->position >= reader->length || depth > NESTING_LIMIT) {
        return STARKCORE_ERROR_ENCODING;
    }
    character = reader->text[reader->position];

    if (character == '"') {
        char *decoded = NULL;
        size_t decodedLength = 0;
        int status = decodeString(reader, &decoded, &decodedLength);
        if (status != STARKCORE_OK) { return status; }
        status = emitPythonString(decoded, decodedLength, out, length, capacity);
        free(decoded);
        return status;
    }

    if (character == '[') {
        int first = 1;
        int status = starkcoreAppend(out, length, capacity, "[", 1);
        if (status != STARKCORE_OK) { return status; }
        reader->position++;
        for (;;) {
            skipSpace(reader);
            if (reader->position >= reader->length) { return STARKCORE_ERROR_ENCODING; }
            if (reader->text[reader->position] == ']') { reader->position++; break; }
            if (!first) {
                if (reader->text[reader->position] != ',') { return STARKCORE_ERROR_ENCODING; }
                reader->position++;
                status = starkcoreAppend(out, length, capacity, ", ", 2);
                if (status != STARKCORE_OK) { return status; }
            }
            first = 0;
            status = emit(reader, out, length, capacity, depth + 1);
            if (status != STARKCORE_OK) { return status; }
        }
        return starkcoreAppend(out, length, capacity, "]", 1);
    }

    if (character == '{') {
        Member *members = NULL;
        int count = 0;
        int capacityMembers = 0;
        int index;
        int status = STARKCORE_OK;
        reader->position++;
        for (;;) {
            skipSpace(reader);
            if (reader->position >= reader->length) { status = STARKCORE_ERROR_ENCODING; break; }
            if (reader->text[reader->position] == '}') { reader->position++; break; }
            if (count > 0) {
                if (reader->text[reader->position] != ',') { status = STARKCORE_ERROR_ENCODING; break; }
                reader->position++;
                skipSpace(reader);
            }
            if (count == capacityMembers) {
                int next = capacityMembers == 0 ? 8 : capacityMembers * 2;
                Member *grown = (Member *)realloc(members, (size_t)next * sizeof(Member));
                if (grown == NULL) { status = STARKCORE_ERROR_MEMORY; break; }
                members = grown;
                capacityMembers = next;
            }
            {
                size_t keyLength = 0;
                status = decodeString(reader, &members[count].key, &keyLength);
                if (status != STARKCORE_OK) { break; }
                skipSpace(reader);
                if (reader->position >= reader->length || reader->text[reader->position] != ':') {
                    free(members[count].key);
                    status = STARKCORE_ERROR_ENCODING;
                    break;
                }
                reader->position++;
                skipSpace(reader);
                members[count].start = reader->position;
                status = skipValue(reader, depth + 1);
                if (status != STARKCORE_OK) { free(members[count].key); break; }
                members[count].end = reader->position;
                count++;
            }
        }
        if (status == STARKCORE_OK) {
            qsort(members, (size_t)count, sizeof(Member), compareMembers);
            status = starkcoreAppend(out, length, capacity, "{", 1);
            for (index = 0; status == STARKCORE_OK && index < count; index++) {
                Reader inner;
                if (index > 0) { status = starkcoreAppend(out, length, capacity, ", ", 2); }
                if (status == STARKCORE_OK) { status = emitPythonString(members[index].key, strlen(members[index].key), out, length, capacity); }
                if (status == STARKCORE_OK) { status = starkcoreAppend(out, length, capacity, ": ", 2); }
                inner.text = reader->text;
                inner.length = members[index].end;
                inner.position = members[index].start;
                if (status == STARKCORE_OK) { status = emit(&inner, out, length, capacity, depth + 1); }
            }
            if (status == STARKCORE_OK) { status = starkcoreAppend(out, length, capacity, "}", 1); }
        }
        for (index = 0; index < count; index++) { free(members[index].key); }
        free(members);
        return status;
    }

    /* literal or number */
    {
        size_t start = reader->position;
        size_t tokenLength;
        while (reader->position < reader->length) {
            character = reader->text[reader->position];
            if (character == ',' || character == '}' || character == ']' || character == ' '
                || character == '\t' || character == '\n' || character == '\r') {
                break;
            }
            reader->position++;
        }
        tokenLength = reader->position - start;
        if (tokenLength == 4 && strncmp(reader->text + start, "true", 4) == 0) { return starkcoreAppend(out, length, capacity, "true", 4); }
        if (tokenLength == 5 && strncmp(reader->text + start, "false", 5) == 0) { return starkcoreAppend(out, length, capacity, "false", 5); }
        if (tokenLength == 4 && strncmp(reader->text + start, "null", 4) == 0) { return starkcoreAppend(out, length, capacity, "null", 4); }
        return emitNumber(reader->text + start, tokenLength, out, length, capacity);
    }
}

int starkcoreJsonPythonDumpsSorted(const char *text, size_t length, char **out, size_t *outLength)
{
    Reader reader;
    char *buffer = NULL;
    size_t bufferLength = 0;
    size_t capacity = 0;
    cJSON *validated;
    int status;

    if (text == NULL || out == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    /* cJSON validates structure and depth first; the tokenizer only ever runs on
       bytes it has accepted */
    validated = cJSON_ParseWithLength(text, length);
    if (validated == NULL) {
        return STARKCORE_ERROR_ENCODING;
    }
    cJSON_Delete(validated);

    reader.text = text;
    reader.length = length;
    reader.position = 0;
    status = emit(&reader, &buffer, &bufferLength, &capacity, 0);
    if (status != STARKCORE_OK) {
        free(buffer);
        return status;
    }
    skipSpace(&reader);
    if (reader.position != reader.length) {
        free(buffer);
        return STARKCORE_ERROR_ENCODING;
    }
    *out = buffer;
    if (outLength != NULL) {
        *outLength = bufferLength;
    }
    return STARKCORE_OK;
}
