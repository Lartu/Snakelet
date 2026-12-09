#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SNAKELET_IMPLEMENTATION
#include "snakelet.h"

struct input {
    char *bytes;
    size_t length;
    size_t capacity;
};

static int append_input(struct input *input, int byte)
{
    size_t capacity;
    char *bytes;
    if (input->length == input->capacity) {
        if (input->capacity > (size_t)-1 / 2)
            return 0;
        capacity = input->capacity ? input->capacity * 2 : 512;
        bytes = (char *)realloc(input->bytes, capacity);
        if (!bytes)
            return 0;
        input->bytes = bytes;
        input->capacity = capacity;
    }
    input->bytes[input->length++] = (char)byte;
    return 1;
}

static int read_input(FILE *stream, struct input *input, int one_line)
{
    int byte;
    int next;
    while ((byte = fgetc(stream)) != EOF) {
        if (one_line && byte == '\r') {
            next = fgetc(stream);
            if (next != EOF && next != '\n' && ungetc(next, stream) == EOF)
                return -1;
            byte = '\n';
        }
        if (!append_input(input, byte))
            return -1;
        if (one_line && byte == '\n')
            break;
    }
    if (ferror(stream))
        return -1;
    return byte == EOF ? 0 : 1;
}

static int write_output(void *context, const char *bytes, size_t length)
{
    return fwrite(bytes, 1, length, (FILE *)context) == length ? 0 : 1;
}

static void report_error(const snakelet_error *error, const char *source)
{
    fflush(stdout);
    if (error->source[0])
        source = error->source;
    if (error->line)
        fprintf(stderr, "%s:%lu: %s\n", source, (unsigned long)error->line, error->message);
    else
        fprintf(stderr, "%s: %s\n", source, error->message);
}

static int run_file(snakelet_vm *vm, const char *path)
{
    struct input input = {NULL, 0, 0};
    FILE *stream = strcmp(path, "-") == 0 ? stdin : fopen(path, "rb");
    const char *name = stream == stdin ? "<stdin>" : path;
    snakelet_error error;
    int read;
    snakelet_status status;
    if (!stream) {
        perror(path);
        return EXIT_FAILURE;
    }
    read = read_input(stream, &input, 0);
    if (stream != stdin && fclose(stream) != 0)
        read = -1;
    if (read < 0) {
        fprintf(stderr, "%s: could not read script\n", name);
        free(input.bytes);
        return EXIT_FAILURE;
    }
    status = snakelet_eval_named(vm, name, input.bytes ? input.bytes : "", input.length, &error);
    free(input.bytes);
    if (status != SNAKELET_OK) {
        report_error(&error, name);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

static int starts_with_word(const char *input, size_t length, const char *word)
{
    size_t n = strlen(word);
    char c;
    if (length < n || memcmp(input, word, n) != 0)
        return 0;
    if (length == n)
        return 1;
    c = input[n];
    return !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
             (c >= '0' && c <= '9') || c == '_');
}

static int starts_block(const char *line, size_t length)
{
    return starts_with_word(line, length, "if") || starts_with_word(line, length, "while") ||
           starts_with_word(line, length, "for") || starts_with_word(line, length, "def") ||
           starts_with_word(line, length, "try");
}

static int continues_block(const char *line, size_t length)
{
    return starts_with_word(line, length, "else") || starts_with_word(line, length, "except") ||
           starts_with_word(line, length, "finally");
}

static void eval_entry(snakelet_vm *vm, struct input *entry)
{
    snakelet_error error;
    if (snakelet_eval_interactive(vm, entry->bytes, entry->length, &error) != SNAKELET_OK)
        report_error(&error, "<stdin>");
    entry->length = 0;
}

static int run_repl(snakelet_vm *vm)
{
    struct input entry = {NULL, 0, 0};
    size_t start, end, content;
    const char *line;
    int read;
    int success = 1;
    for (;;) {
        fputs(entry.length ? "... " : ">>> ", stdout);
        if (fflush(stdout) != 0) {
            success = 0;
            break;
        }
        start = entry.length;
        read = read_input(stdin, &entry, 1);
        if (read < 0) {
            fputs("snek: could not read input\n", stderr);
            success = 0;
            break;
        }
        end = entry.length;
        if (end != start) {
            line = entry.bytes + start;
            content = start;
            while (content < end && (entry.bytes[content] == ' ' || entry.bytes[content] == '\n'))
                ++content;
            if (content == end || entry.bytes[content] == '#') {
                entry.length = start;
                if (content == end && start)
                    eval_entry(vm, &entry);
            } else if (!start || content == start) {
                if (start && !continues_block(line, end - start) && line[0] != '\t') {
                    entry.length = start;
                    eval_entry(vm, &entry);
                    memmove(entry.bytes, line, end - start);
                    entry.length = end - start;
                    start = 0;
                }
                if (!start && !starts_block(entry.bytes, entry.length))
                    eval_entry(vm, &entry);
            }
        }
        if (!read) {
            if (entry.length)
                eval_entry(vm, &entry);
            fputc('\n', stdout);
            break;
        }
    }
    free(entry.bytes);
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}

int main(int argc, char **argv)
{
    snakelet_vm *vm;
    int result;
    if (argc == 2 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        puts("Usage: snek [script-file]\nRun without a file for the interactive prompt.\nUse - to run a script from standard input.");
        return EXIT_SUCCESS;
    }
    if (argc > 2) {
        fputs("Usage: snek [script-file]\n", stderr);
        return EXIT_FAILURE;
    }
    vm = snakelet_open(write_output, stdout);
    if (!vm) {
        fputs("snek: could not open the interpreter\n", stderr);
        return EXIT_FAILURE;
    }
    result = argc == 2 ? run_file(vm, argv[1]) : run_repl(vm);
    snakelet_close(vm);
    if (fflush(stdout) != 0)
        return EXIT_FAILURE;
    return result;
}
