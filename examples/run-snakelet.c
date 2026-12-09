#include <stdio.h>
#include <stdlib.h>

#define SNAKELET_IMPLEMENTATION
#include "../snakelet.h"

static int write_output(void *context, const char *bytes, size_t length)
{
    FILE *output = (FILE *)context;
    return fwrite(bytes, 1, length, output) == length ? 0 : 1;
}

int main(int argc, char **argv)
{
    FILE *input;
    char *source;
    long file_size;
    size_t length;
    snakelet_error error;
    snakelet_status status;
    const char *path = argc > 1 ? argv[1] : "snakelet.txt";

    input = fopen(path, "rb");
    if (!input) {
        perror(path);
        return EXIT_FAILURE;
    }
    file_size = -1;
    if (fseek(input, 0, SEEK_END) == 0)
        file_size = ftell(input);
    if (file_size < 0 || (unsigned long)file_size != (size_t)file_size ||
        fseek(input, 0, SEEK_SET) != 0) {
        fprintf(stderr, "%s: could not get file size\n", path);
        fclose(input);
        return EXIT_FAILURE;
    }
    length = (size_t)file_size;
    source = (char *)malloc(length ? length : 1);
    if (!source || fread(source, 1, length, input) != length) {
        fprintf(stderr, "%s: could not read script\n", path);
        free(source);
        fclose(input);
        return EXIT_FAILURE;
    }
    fclose(input);

    status = snakelet_run(source, length, write_output, stdout, &error);
    free(source);
    if (status != SNAKELET_OK) {
        if (error.line)
            fprintf(stderr, "%s:%lu: %s\n", path, (unsigned long)error.line, error.message);
        else
            fprintf(stderr, "%s: %s\n", path, error.message);
        return EXIT_FAILURE;
    }
    return fflush(stdout) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
