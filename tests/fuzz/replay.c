/*
 * Feeds every seed in tests/fuzz/corpus through the fuzz target once.
 *
 * libFuzzer needs clang and its runtime, which Apple's Command Line Tools do
 * not ship, so "make fuzz" cannot run on a stock mac. This driver builds with
 * any C99 compiler under asan and ubsan and replays the committed corpus, so
 * the harness and its assertions are exercised everywhere, and a crash the
 * fuzzer once found stays a regression test after its input is committed.
 */

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int LLVMFuzzerTestOneInput(const unsigned char *data, size_t size);

int main(int argc, char **argv)
{
    const char *directory = argc > 1 ? argv[1] : "tests/fuzz/corpus";
    DIR *handle = opendir(directory);
    struct dirent *entry;
    int count = 0;

    if (handle == NULL) {
        printf("could not open %s\n", directory);
        return 1;
    }
    while ((entry = readdir(handle)) != NULL) {
        char path[1024];
        FILE *file;
        unsigned char *buffer;
        long size;

        if (entry->d_name[0] == '.') {
            continue;
        }
        snprintf(path, sizeof(path), "%s/%s", directory, entry->d_name);
        file = fopen(path, "rb");
        if (file == NULL) {
            continue;
        }
        fseek(file, 0, SEEK_END);
        size = ftell(file);
        fseek(file, 0, SEEK_SET);
        buffer = (unsigned char *)malloc((size_t)size + 1);
        if (buffer == NULL || fread(buffer, 1, (size_t)size, file) != (size_t)size) {
            free(buffer);
            fclose(file);
            continue;
        }
        fclose(file);
        LLVMFuzzerTestOneInput(buffer, (size_t)size);
        free(buffer);
        count++;
    }
    closedir(handle);
    printf("  ok   %d corpus inputs replayed with no crash, leak or assertion failure\n", count);
    return 0;
}
