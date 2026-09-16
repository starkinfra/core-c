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
    cJSON *item = STARKCORE_TO_CJSON(value);
    if (item == NULL) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    /* Appending an array to itself is the one failure where value must survive:
       it is the same handle as array, which the caller still owns. */
    if (item == node) {
        return STARKCORE_ERROR_ARGUMENT;
    }
    /* Ownership transfers on the failing paths too, exactly as set_json does
       through setMember, so one error handler is correct for both. */
    if (node == NULL || !cJSON_IsArray(node)) {
        cJSON_Delete(item);
        return STARKCORE_ERROR_ARGUMENT;
    }
    if (!cJSON_AddItemToArray(node, item)) {
        cJSON_Delete(item);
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
    char *key;         /* decoded; may contain NUL, so the length travels with it */
    size_t keyLength;
    int order;         /* position in the input, so the sort is total and the
                          last of a repeated key can be identified */
    size_t start;      /* value token span in the original text */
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
            /*
             * loads(content) in _is_signature_valid is strict=True, the
             * default, and CPython's py_scanstring raises "Invalid control
             * character" on a raw byte below 0x20. cJSON accepts all 32, so
             * this was the last place C returned OK for a document
             * core-python refuses to load. The check sits on the raw byte
             * rather than on the decoded code point, so the escaped forms
             * a genuine event may legitimately carry still pass.
             *
             * One site, three positions: this function decodes keys, string
             * values and the strings skipValue walks inside a member the
             * last-wins collapse discards, so the check cannot go positional
             * the way the emitter's UTF-8 validation did.
             */
            if ((unsigned char)character < 0x20) { free(buffer); return STARKCORE_ERROR_ENCODING; }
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

static int isContinuation(const char *text, size_t textLength, size_t index)
{
    return index < textLength && ((unsigned char)text[index] & 0xc0) == 0x80;
}

/*
 * One UTF-8 sequence to a code point, strictly.
 *
 * The decoder this replaces dispatched on the lead byte alone, so a truncated,
 * overlong or out-of-range sequence silently produced *some* code point. That
 * made the mapping many-to-one, and the only caller is the signature fallback:
 * two different bodies normalizing onto the same text means bytes that were
 * never signed verify against a signature over bytes that were.
 *
 * Surrogates ARE accepted, because that is what python does: json.loads decodes
 * bytes with the surrogatepass error handler, so "\xed\xa0\x80" becomes U+D800
 * and dumps re-emits it as "\ud800". Everything else CPython rejects is
 * rejected here: bad continuation bytes, overlong forms, lead bytes above 0xf4
 * and code points above U+10FFFF.
 */
static int decodeUtf8(const char *text, size_t textLength, size_t index, unsigned int *codePoint, size_t *width)
{
    unsigned char byte = (unsigned char)text[index];
    if (byte < 0x80) {
        *codePoint = byte;
        *width = 1;
        return STARKCORE_OK;
    }
    if ((byte & 0xe0) == 0xc0 && isContinuation(text, textLength, index + 1)) {
        *codePoint = ((unsigned int)(byte & 0x1f) << 6) | (unsigned int)((unsigned char)text[index + 1] & 0x3f);
        *width = 2;
        return *codePoint < 0x80 ? STARKCORE_ERROR_ENCODING : STARKCORE_OK;
    }
    if ((byte & 0xf0) == 0xe0 && isContinuation(text, textLength, index + 1) && isContinuation(text, textLength, index + 2)) {
        *codePoint = ((unsigned int)(byte & 0x0f) << 12) | ((unsigned int)((unsigned char)text[index + 1] & 0x3f) << 6)
                   | (unsigned int)((unsigned char)text[index + 2] & 0x3f);
        *width = 3;
        return *codePoint < 0x800 ? STARKCORE_ERROR_ENCODING : STARKCORE_OK;
    }
    if ((byte & 0xf8) == 0xf0 && isContinuation(text, textLength, index + 1)
        && isContinuation(text, textLength, index + 2) && isContinuation(text, textLength, index + 3)) {
        *codePoint = ((unsigned int)(byte & 0x07) << 18) | ((unsigned int)((unsigned char)text[index + 1] & 0x3f) << 12)
                   | ((unsigned int)((unsigned char)text[index + 2] & 0x3f) << 6) | (unsigned int)((unsigned char)text[index + 3] & 0x3f);
        *width = 4;
        if (*codePoint < 0x10000 || *codePoint > 0x10ffff) {
            return STARKCORE_ERROR_ENCODING;
        }
        return STARKCORE_OK;
    }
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
        unsigned int codePoint;
        size_t width;
        status = decodeUtf8(text, textLength, index, &codePoint, &width);
        if (status != STARKCORE_OK) { return status; }
        index += width;
        if (codePoint == '"') { status = starkcoreAppend(out, length, capacity, "\\\"", 2); }
        else if (codePoint == '\\') { status = starkcoreAppend(out, length, capacity, "\\\\", 2); }
        else if (codePoint == '\n') { status = starkcoreAppend(out, length, capacity, "\\n", 2); }
        else if (codePoint == '\r') { status = starkcoreAppend(out, length, capacity, "\\r", 2); }
        else if (codePoint == '\t') { status = starkcoreAppend(out, length, capacity, "\\t", 2); }
        else if (codePoint == '\b') { status = starkcoreAppend(out, length, capacity, "\\b", 2); }
        else if (codePoint == '\f') { status = starkcoreAppend(out, length, capacity, "\\f", 2); }
        /* ESCAPE_ASCII is ([\\"]|[^ -~]), so everything above '~' is escaped -
           U+007F included, which the C encoder used to pass through raw. */
        else if (codePoint < 0x20 || (codePoint > 0x7e && codePoint < 0x10000)) {
            char escaped[6];
            escaped[0] = '\\'; escaped[1] = 'u';
            escaped[2] = hex[(codePoint >> 12) & 0xf]; escaped[3] = hex[(codePoint >> 8) & 0xf];
            escaped[4] = hex[(codePoint >> 4) & 0xf]; escaped[5] = hex[codePoint & 0xf];
            status = starkcoreAppend(out, length, capacity, escaped, 6);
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

static int isDigitByte(char character)
{
    return character >= '0' && character <= '9';
}

/*
 * python's scanner matches NUMBER_RE and raises JSONDecodeError on anything
 * else:  -?(0|[1-9]\d*)(\.\d+)?([eE][-+]?\d+)?
 *
 * cJSON's pre-validation is looser - it accepts a leading zero ("00", "0123")
 * and a bare trailing radix ("1.", "1.e5") - and the tokenizer only splits on
 * a delimiter, so emitNumber used to trust tokens json.loads refuses. The
 * integer path then emitted them VERBATIM, printing bytes python could never
 * produce ("{"a": 00}"), and the float path printed a value python never
 * computed. The grammar below admits every token python admits, so nothing a
 * genuine event can carry is narrowed.
 */
static int isPythonNumberToken(const char *token, size_t tokenLength)
{
    size_t index = 0;
    size_t start;

    if (index < tokenLength && token[index] == '-') { index++; }
    if (index >= tokenLength || !isDigitByte(token[index])) { return 0; }

    start = index;
    while (index < tokenLength && isDigitByte(token[index])) { index++; }
    /* a lone 0, or [1-9] then any digits: "00" and "0123" are exactly the
       tokens cJSON accepts and python does not */
    if (token[start] == '0' && index - start != 1) { return 0; }

    if (index < tokenLength && token[index] == '.') {
        index++;
        start = index;
        while (index < tokenLength && isDigitByte(token[index])) { index++; }
        if (index == start) { return 0; }
    }
    if (index < tokenLength && (token[index] == 'e' || token[index] == 'E')) {
        index++;
        if (index < tokenLength && (token[index] == '+' || token[index] == '-')) { index++; }
        start = index;
        while (index < tokenLength && isDigitByte(token[index])) { index++; }
        if (index == start) { return 0; }
    }
    return index == tokenLength;
}

static int isLiteralToken(const char *token, size_t tokenLength)
{
    if (tokenLength == 4 && strncmp(token, "true", 4) == 0) { return 1; }
    if (tokenLength == 5 && strncmp(token, "false", 5) == 0) { return 1; }
    if (tokenLength == 4 && strncmp(token, "null", 4) == 0) { return 1; }
    return 0;
}

/*
 * The one place a literal-or-number token is isolated and judged, for both the
 * emitting pass and the skipping pass.
 *
 * It has to be one place. json.loads scans the WHOLE document before it builds
 * any dict, so a token it refuses rejects the document even when the member
 * holding it is a duplicate the last-wins collapse throws away and never emits.
 * Validating only where a token gets PRINTED was positional in exactly the way
 * the per-emitted-string UTF-8 check was: {"x":0.,"x":1e-5} normalized fine
 * while python raised, because "0." was walked by skipValue and never reached
 * emitNumber.
 */
static int readToken(Reader *reader, const char **token, size_t *tokenLength)
{
    size_t start = reader->position;
    while (reader->position < reader->length) {
        char character = reader->text[reader->position];
        if (character == ',' || character == '}' || character == ']' || character == ' '
            || character == '\t' || character == '\n' || character == '\r') {
            break;
        }
        reader->position++;
    }
    *token = reader->text + start;
    *tokenLength = reader->position - start;
    if (isLiteralToken(*token, *tokenLength)) { return STARKCORE_OK; }
    if (isPythonNumberToken(*token, *tokenLength)) { return STARKCORE_OK; }
    return STARKCORE_ERROR_ENCODING;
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
        /* literal or number, judged by the same rule the emitting pass uses */
        {
            const char *token = NULL;
            size_t tokenLength = 0;
            return readToken(reader, &token, &tokenLength);
        }
    }
}

/*
 * python sorts dict keys by code point, and UTF-8 byte order is code point
 * order, so a byte compare over the decoded key is the same ordering - but it
 * has to be memcmp over the decoded length, because a key may legitimately
 * contain U+0000 and strcmp would stop there.
 *
 * The input position breaks ties. qsort is not stable, and the emit step needs
 * to know which of several equal keys came last: python builds a dict, so a
 * repeated key keeps the last value.
 */
static int compareMembers(const void *left, const void *right)
{
    const Member *first = (const Member *)left;
    const Member *second = (const Member *)right;
    size_t shortest = first->keyLength < second->keyLength ? first->keyLength : second->keyLength;
    int difference = shortest == 0 ? 0 : memcmp(first->key, second->key, shortest);
    if (difference != 0) {
        return difference;
    }
    if (first->keyLength != second->keyLength) {
        return first->keyLength < second->keyLength ? -1 : 1;
    }
    if (first->order == second->order) {
        return 0;
    }
    return first->order < second->order ? -1 : 1;
}

/* The token has already been judged by readToken, so this only has to split it
   the way python does: int or float. */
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
        char formatted[64];
        double value;
        /* Not strtod: the token spells its radix '.' as JSON requires, and
           strtod reads LC_NUMERIC's separator instead, truncating "1.5" to 1
           under pt_BR and silently signing or rejecting the wrong bytes. */
        if (starkcoreParseNumberPython(token, tokenLength, &value) != STARKCORE_OK) {
            return STARKCORE_ERROR_ENCODING;
        }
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
                status = decodeString(reader, &members[count].key, &members[count].keyLength);
                if (status != STARKCORE_OK) { break; }
                skipSpace(reader);
                if (reader->position >= reader->length || reader->text[reader->position] != ':') {
                    free(members[count].key);
                    status = STARKCORE_ERROR_ENCODING;
                    break;
                }
                reader->position++;
                skipSpace(reader);
                members[count].order = count;
                members[count].start = reader->position;
                status = skipValue(reader, depth + 1);
                if (status != STARKCORE_OK) { free(members[count].key); break; }
                members[count].end = reader->position;
                count++;
            }
        }
        if (status == STARKCORE_OK) {
            int emitted = 0;
            qsort(members, (size_t)count, sizeof(Member), compareMembers);
            status = starkcoreAppend(out, length, capacity, "{", 1);
            for (index = 0; status == STARKCORE_OK && index < count; index++) {
                Reader inner;
                /* json.loads builds a dict, so only the last of a repeated key
                   survives. The sort put equal keys in input order, so any
                   member followed by an equal key is one python discarded. */
                if (index + 1 < count && members[index].keyLength == members[index + 1].keyLength
                    && (members[index].keyLength == 0
                        || memcmp(members[index].key, members[index + 1].key, members[index].keyLength) == 0)) {
                    continue;
                }
                if (emitted > 0) { status = starkcoreAppend(out, length, capacity, ", ", 2); }
                emitted++;
                if (status == STARKCORE_OK) { status = emitPythonString(members[index].key, members[index].keyLength, out, length, capacity); }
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
        const char *token = NULL;
        size_t tokenLength = 0;
        int status = readToken(reader, &token, &tokenLength);
        if (status != STARKCORE_OK) { return status; }
        /* readToken admitted only a literal or a NUMBER_RE token and rejects an
           empty one, so the first byte already says which literal this is */
        if (token[0] == 't') { return starkcoreAppend(out, length, capacity, "true", 4); }
        if (token[0] == 'f') { return starkcoreAppend(out, length, capacity, "false", 5); }
        if (token[0] == 'n') { return starkcoreAppend(out, length, capacity, "null", 4); }
        return emitNumber(token, tokenLength, out, length, capacity);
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

    /*
     * The whole document, not just the strings that get emitted.
     *
     * python reaches json.loads with bytes, and json.loads decodes them in one
     * shot - s.decode(detect_encoding(s), "surrogatepass") - before it builds
     * any dict. So a bad sequence anywhere rejects the document, including
     * inside a duplicate member the last-wins collapse below discards without
     * ever emitting it. Validating only per emitted string was positional and
     * therefore strictly more permissive than the reference on the one path
     * that decides whether a webhook is authentic.
     */
    {
        size_t scan = 0;
        while (scan < length) {
            unsigned int codePoint;
            size_t width;
            if (decodeUtf8(text, length, scan, &codePoint, &width) != STARKCORE_OK) {
                return STARKCORE_ERROR_ENCODING;
            }
            scan += width;
        }
    }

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
