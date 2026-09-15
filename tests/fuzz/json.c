/*
 * libFuzzer over the only code in this library that consumes untrusted bytes.
 *
 * starkcoreJsonPythonDumpsSorted runs on webhook content BEFORE any signature
 * has been accepted (parse.c, from starkcore_parse_verify with caller-supplied
 * content), behind some 400 hand-written lines: decodeString, emitPythonString,
 * skipValue and emit. H2, L1 and L3 were all reachable from minutes of
 * coverage-guided fuzzing over this one entry point, which is why it exists.
 *
 *   make fuzz                    60 seconds, the CI budget
 *   make fuzz FUZZ_SECONDS=0     until stopped
 *   make fuzz-replay             the committed corpus, no libFuzzer needed
 *
 * clang only: libFuzzer is not in gcc, and Apple's Command Line Tools ship no
 * libFuzzer runtime either, which is what fuzz-replay is for. Both entry points
 * already take a pointer and a length, so no framing is invented here - the
 * fuzzer's buffer is handed over as-is, including embedded NULs and invalid
 * UTF-8, which is the point.
 *
 * The properties asserted are the ones a verifier depends on:
 *   - neither call crashes, reads out of bounds or leaks (asan and ubsan are on)
 *   - a non-OK status leaves the out parameters untouched, so a caller that
 *     checks the status never frees or reads a stale pointer
 *   - the reported length is the string length, since the normalized text is
 *     handed to a signature verifier as a counted buffer
 *   - normalizing is a fixed point: whenever the normalized text normalizes
 *     again, it must do so to the same bytes. Any drift would mean the text the
 *     verifier sees depends on how many times it has been through.
 *
 * Two classes deliberately do NOT re-normalize, and the assertion allows for it
 * rather than pretending otherwise. Both were found by this harness on its
 * first run, both are fail-closed - starkcore_parse_verify returns
 * STARKCORE_ERROR_SIGNATURE, never OK - and both live in the cJSON
 * pre-validation pass, not in this library's own code:
 *
 *   - a lone surrogate. The three bytes ED A0 80 normalize to a six-character
 *     \\uD800 escape, which python's json.loads accepts and cJSON rejects as an
 *     unpaired surrogate.
 *   - a non-finite number. 1e400 normalizes to Infinity, which python's json
 *     accepts as a literal and cJSON does not.
 *
 * Fixing either means patching vendored upstream code to be more permissive
 * about input a webhook should never carry, which is the wrong trade for a
 * verifier: rejecting is the safe direction.
 */

#include <assert.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"

int LLVMFuzzerTestOneInput(const unsigned char *data, size_t size);

int LLVMFuzzerTestOneInput(const unsigned char *data, size_t size)
{
    const char *text = (const char *)data;
    starkcore_json *parsed = NULL;
    char *normalized = NULL;
    size_t normalizedLength = 0;
    int status;

    status = starkcore_json_parse(text, size, &parsed);
    assert(status == STARKCORE_OK || parsed == NULL);
    if (status == STARKCORE_OK) {
        char *printed = NULL;
        size_t printedLength = 0;
        if (starkcore_json_print(parsed, &printed, &printedLength) == STARKCORE_OK) {
            assert(printedLength == strlen(printed));
            starkcore_free(printed);
        }
        starkcore_json_free(parsed);
    }

    status = starkcoreJsonPythonDumpsSorted(text, size, &normalized, &normalizedLength);
    if (status != STARKCORE_OK) {
        assert(normalized == NULL);
        return 0;
    }
    assert(normalizedLength == strlen(normalized));

    {
        char *again = NULL;
        size_t againLength = 0;
        int second = starkcoreJsonPythonDumpsSorted(normalized, normalizedLength, &again, &againLength);
        if (second != STARKCORE_OK) {
            assert(again == NULL);
            free(normalized);
            return 0;
        }
        assert(againLength == normalizedLength);
        assert(memcmp(again, normalized, againLength) == 0);
        free(again);
    }
    free(normalized);
    return 0;
}
