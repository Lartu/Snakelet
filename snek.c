#if !defined(_WIN32) && !defined(_XOPEN_SOURCE)
#define _XOPEN_SOURCE 700
#endif
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <stdint.h>
#else
#include <dirent.h>
#include <unistd.h>
#endif

#define SNAKELET_IMPLEMENTATION
#include "snakelet.h"

#define SNEK_VERSION "1.0"

struct invocation {
    const char *script;
    char *script_path;
    int argc;
    char **argv;
};

#ifdef _WIN32
#define PATH_SEPARATOR '\\'
#else
#define PATH_SEPARATOR '/'
#endif

static void build_date(char date[11])
{
    static const char months[][4] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    const char *compiled = __DATE__;
    int month;
    for (month = 0; month < 12; ++month) {
        if (strncmp(compiled, months[month], 3) == 0)
            break;
    }
    memcpy(date, compiled + 7, 4);
    date[4] = '-';
    date[5] = (char)('0' + (month + 1) / 10);
    date[6] = (char)('0' + (month + 1) % 10);
    date[7] = '-';
    date[8] = compiled[4] == ' ' ? '0' : compiled[4];
    date[9] = compiled[5];
    date[10] = '\0';
}

static int show_version(void)
{
    char date[11];
    build_date(date);
    printf("\nThis is Snakelet version " SNEK_VERSION ". Hissss!!\n"
           "2026, created by Lartu (www.lartu.net).\n"
           "This binary was compiled on %s at %.5s.\n\n", date, __TIME__);
    return fflush(stdout) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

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
        if (input->capacity > (size_t)-1 / 2) {
            errno = ENOMEM;
            return 0;
        }
        capacity = input->capacity ? input->capacity * 2 : 512;
        bytes = (char *)realloc(input->bytes, capacity);
        if (!bytes) {
            errno = ENOMEM;
            return 0;
        }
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

static snakelet_status accept_input(snakelet_vm *vm, void *context)
{
    struct input input = {NULL, 0, 0};
    size_t count = snakelet_top(vm);
    const char *prompt;
    size_t length;
    int until_eof = 0;
    int read;
    snakelet_status status;
    (void)context;
    if (count > 2 ||
        (count == 2 && snakelet_bool_at(vm, 1, &until_eof) != SNAKELET_OK))
        return SNAKELET_TYPE_ERROR;
    if (count > 0) {
        if (snakelet_string_at(vm, 0, &prompt, &length) != SNAKELET_OK)
            return SNAKELET_TYPE_ERROR;
        if (write_output(stdout, prompt, length) != 0)
            return SNAKELET_RUNTIME_ERROR;
    }
    if (fflush(stdout) != 0)
        return SNAKELET_RUNTIME_ERROR;
    read = read_input(stdin, &input, !until_eof);
    if (read < 0) {
        status = SNAKELET_RUNTIME_ERROR;
    } else if (!until_eof && input.length == 0) {
        status = snakelet_push_none(vm);
    } else {
        if (!until_eof && input.bytes[input.length - 1] == '\n')
            --input.length;
        status = snakelet_push_string(vm, input.bytes ? input.bytes : "", input.length);
    }
    free(input.bytes);
    return status;
}

static snakelet_status path_argument(snakelet_vm *vm, size_t index, const char **path)
{
    const char *bytes;
    char *copy;
    sk_text storage;
    size_t length;
    snakelet_status status = snakelet_string_at(vm, index, &bytes, &length);
    if (status != SNAKELET_OK)
        return status;
    if (memchr(bytes, '\0', length))
        return SNAKELET_VALUE_ERROR;
    if (length == (size_t)-1)
        return SNAKELET_OUT_OF_MEMORY;
    /* OS calls need a NUL-terminated path. This copy lives in the VM heap. */
    copy = sk_alloc_text(vm, &storage, length + 1, 0);
    memcpy(copy, bytes, length);
    copy[length] = '\0';
    *path = copy;
    return SNAKELET_OK;
}

static snakelet_status file_error(snakelet_vm *vm, const char *operation,
                                  const char *path, int error)
{
    const char *reason = error ? strerror(error) : "I/O error";
    size_t op_length = strlen(operation), path_length = strlen(path), reason_length = strlen(reason);
    size_t overhead = op_length + reason_length + 5;
    char *message;
    snakelet_status status;
    if (path_length > (size_t)-1 - overhead)
        return SNAKELET_OUT_OF_MEMORY;
    message = (char *)malloc(path_length + overhead);
    if (!message)
        return SNAKELET_OUT_OF_MEMORY;
    memcpy(message, operation, op_length);
    memcpy(message + op_length, " '", 2);
    memcpy(message + op_length + 2, path, path_length);
    memcpy(message + op_length + 2 + path_length, "': ", 3);
    memcpy(message + op_length + 5 + path_length, reason, reason_length);
    status = snakelet_push_string(vm, message, path_length + overhead);
    free(message);
    return status == SNAKELET_OK ? SNAKELET_RUNTIME_ERROR : status;
}

static snakelet_status file_read(snakelet_vm *vm, void *context)
{
    struct input input = {NULL, 0, 0};
    const char *path;
    FILE *stream;
    int error;
    snakelet_status status;
    (void)context;
    if (snakelet_top(vm) != 1)
        return SNAKELET_TYPE_ERROR;
    status = path_argument(vm, 0, &path);
    if (status != SNAKELET_OK)
        return status;
    stream = fopen(path, "rb");
    if (!stream)
        return file_error(vm, "Cannot read", path, errno);
    errno = 0;
    error = read_input(stream, &input, 0) < 0 ? (errno ? errno : EIO) : 0;
    if (fclose(stream) != 0 && !error)
        error = errno;
    if (error) {
        free(input.bytes);
        return file_error(vm, "Cannot read", path, error);
    }
    status = snakelet_push_string(vm, input.bytes ? input.bytes : "", input.length);
    free(input.bytes);
    return status;
}

static snakelet_status write_file(snakelet_vm *vm, const char *mode, const char *operation)
{
    const char *path, *text;
    size_t length;
    FILE *stream;
    int error;
    snakelet_status status;
    if (snakelet_top(vm) != 2 || snakelet_string_at(vm, 1, &text, &length) != SNAKELET_OK)
        return SNAKELET_TYPE_ERROR;
    status = path_argument(vm, 0, &path);
    if (status != SNAKELET_OK)
        return status;
    stream = fopen(path, mode);
    if (!stream)
        return file_error(vm, operation, path, errno);
    errno = 0;
    error = fwrite(text, 1, length, stream) != length ? (errno ? errno : EIO) : 0;
    if (fclose(stream) != 0 && !error)
        error = errno;
    return error ? file_error(vm, operation, path, error) : SNAKELET_OK;
}

static snakelet_status file_write(snakelet_vm *vm, void *context)
{
    (void)context;
    return write_file(vm, "wb", "Cannot write");
}

static snakelet_status file_append(snakelet_vm *vm, void *context)
{
    (void)context;
    return write_file(vm, "ab", "Cannot append to");
}

static snakelet_status file_exists(snakelet_vm *vm, void *context)
{
    const char *path;
    struct stat info;
    snakelet_status status;
    (void)context;
    if (snakelet_top(vm) != 1)
        return SNAKELET_TYPE_ERROR;
    status = path_argument(vm, 0, &path);
    if (status != SNAKELET_OK)
        return status;
    if (stat(path, &info) == 0)
        return snakelet_push_bool(vm, 1);
    if (errno == ENOENT || errno == ENOTDIR)
        return snakelet_push_bool(vm, 0);
    return file_error(vm, "Cannot check", path, errno);
}

static snakelet_status file_mkdir(snakelet_vm *vm, void *context)
{
    const char *path;
    int result;
    snakelet_status status;
    (void)context;
    if (snakelet_top(vm) != 1)
        return SNAKELET_TYPE_ERROR;
    status = path_argument(vm, 0, &path);
    if (status != SNAKELET_OK)
        return status;
#ifdef _WIN32
    result = _mkdir(path);
#else
    result = mkdir(path, 0777);
#endif
    return result != 0 ? file_error(vm, "Cannot create directory", path, errno) : SNAKELET_OK;
}

static snakelet_status file_rename(snakelet_vm *vm, void *context)
{
    const char *source, *target;
    snakelet_status status;
    (void)context;
    if (snakelet_top(vm) != 2)
        return SNAKELET_TYPE_ERROR;
    status = path_argument(vm, 0, &source);
    if (status == SNAKELET_OK)
        status = path_argument(vm, 1, &target);
    if (status != SNAKELET_OK)
        return status;
    return rename(source, target) != 0 ? file_error(vm, "Cannot rename", source, errno) : SNAKELET_OK;
}

static snakelet_status file_remove(snakelet_vm *vm, void *context)
{
    const char *path;
    int result;
    snakelet_status status;
#ifdef _WIN32
    struct stat info;
#endif
    (void)context;
    if (snakelet_top(vm) != 1)
        return SNAKELET_TYPE_ERROR;
    status = path_argument(vm, 0, &path);
    if (status != SNAKELET_OK)
        return status;
#ifdef _WIN32
    if (stat(path, &info) == 0 && (info.st_mode & _S_IFDIR))
        result = _rmdir(path);
    else
#endif
        result = remove(path);
    return result != 0 ? file_error(vm, "Cannot remove", path, errno) : SNAKELET_OK;
}

static snakelet_status add_table_string(snakelet_vm *vm, size_t table,
                                        size_t index, const char *text)
{
    snakelet_status status = snakelet_push_number(vm, (double)index);
    if (status == SNAKELET_OK)
        status = snakelet_push_string(vm, text, strlen(text));
    if (status == SNAKELET_OK)
        status = snakelet_set_key(vm, table, table + 1, table + 2);
    if (status == SNAKELET_OK)
        snakelet_pop(vm, 2);
    return status;
}

static int path_separator(char c)
{
#ifdef _WIN32
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

static int has_drive_prefix(const char *path, size_t length)
{
#ifdef _WIN32
    return length >= 2 && path[1] == ':' &&
        ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'));
#else
    (void)path;
    (void)length;
    return 0;
#endif
}

static snakelet_status path_join(snakelet_vm *vm, void *context)
{
    size_t i, count = snakelet_top(vm), length = 0, size;
    const char *part;
    struct input output = {NULL, 0, 0};
    snakelet_status status;
    (void)context;
    if (count < 2)
        return SNAKELET_TYPE_ERROR;
    for (i = 0; i < count; ++i) {
        status = snakelet_string_at(vm, i, &part, &size);
        if (status != SNAKELET_OK)
            return status;
        if (memchr(part, '\0', size))
            return SNAKELET_VALUE_ERROR;
        if (size >= (size_t)-1 - length)
            return SNAKELET_OUT_OF_MEMORY;
        length += size + 1;
    }
    output.bytes = (char *)malloc(length);
    if (!output.bytes)
        return SNAKELET_OUT_OF_MEMORY;
    for (i = 0; i < count; ++i) {
        snakelet_string_at(vm, i, &part, &size);
        if (size == 0)
            continue;
        if (has_drive_prefix(part, size))
            output.length = 0;
        else if (path_separator(part[0])) {
            /* A Windows path rooted on the current drive keeps that drive. */
            output.length = size > 1 && path_separator(part[1]) ? 0 :
                has_drive_prefix(output.bytes, output.length) ? 2 : 0;
        } else if (output.length && !path_separator(output.bytes[output.length - 1]) &&
                   !(output.length == 2 && has_drive_prefix(output.bytes, output.length))) {
            output.bytes[output.length++] = PATH_SEPARATOR;
        }
        memcpy(output.bytes + output.length, part, size);
        output.length += size;
    }
    status = snakelet_push_string(vm, output.bytes, output.length);
    free(output.bytes);
    return status;
}

static snakelet_status file_list(snakelet_vm *vm, void *context)
{
    const char *path, *name;
    size_t index = 0;
    int error = 0;
    snakelet_status status;
#ifdef _WIN32
    struct _finddata_t entry;
    struct stat info;
    intptr_t directory;
    char *pattern;
    size_t length;
#else
    DIR *directory;
    struct dirent *entry;
#endif
    (void)context;
    if (snakelet_top(vm) != 1)
        return SNAKELET_TYPE_ERROR;
    status = path_argument(vm, 0, &path);
    if (status != SNAKELET_OK)
        return status;
    status = snakelet_push_table(vm);
    if (status != SNAKELET_OK)
        return status;
#ifdef _WIN32
    if (stat(path, &info) != 0)
        return file_error(vm, "Cannot list directory", path, errno);
    if (!(info.st_mode & _S_IFDIR))
        return file_error(vm, "Cannot list directory", path, ENOTDIR);
    length = strlen(path);
    if (length > (size_t)-1 - 3)
        return SNAKELET_OUT_OF_MEMORY;
    pattern = (char *)malloc(length + 3);
    if (!pattern)
        return SNAKELET_OUT_OF_MEMORY;
    memcpy(pattern, path, length);
    if (length && !path_separator(pattern[length - 1]))
        pattern[length++] = PATH_SEPARATOR;
    pattern[length++] = '*';
    pattern[length] = '\0';
    directory = _findfirst(pattern, &entry);
    error = errno;
    free(pattern);
    if (directory == -1)
        return error == ENOENT ? SNAKELET_OK : file_error(vm, "Cannot list directory", path, error);
    error = 0;
    do {
        name = entry.name;
#else
    directory = opendir(path);
    if (!directory)
        return file_error(vm, "Cannot list directory", path, errno);
    for (;;) {
        errno = 0;
        entry = readdir(directory);
        if (!entry) {
            error = errno;
            break;
        }
        name = entry->d_name;
#endif
        if (strcmp(name, ".") != 0 && strcmp(name, "..") != 0) {
            status = add_table_string(vm, 1, index++, name);
            if (status != SNAKELET_OK)
                break;
        }
#ifdef _WIN32
        if (_findnext(directory, &entry) != 0) {
            if (errno != ENOENT)
                error = errno;
            break;
        }
    } while (1);
    if (_findclose(directory) != 0 && !error)
#else
    }
    if (closedir(directory) != 0 && !error)
#endif
        error = errno;
    if (status != SNAKELET_OK)
        return status;
    if (error) {
        snakelet_pop(vm, 1);
        return file_error(vm, "Cannot list directory", path, error);
    }
    return SNAKELET_OK;
}

static snakelet_status sys_cwd(snakelet_vm *vm, void *context)
{
    char *path, *result;
    size_t size = 256;
    int error;
    snakelet_status status;
    (void)context;
    if (snakelet_top(vm) != 0)
        return SNAKELET_TYPE_ERROR;
    for (;;) {
        path = (char *)malloc(size);
        if (!path)
            return SNAKELET_OUT_OF_MEMORY;
#ifdef _WIN32
        result = _getcwd(path, (int)size);
#else
        result = getcwd(path, size);
#endif
        if (result) {
            status = snakelet_push_string(vm, path, strlen(path));
            free(path);
            return status;
        }
        error = errno;
        free(path);
        if (error != ERANGE || size > INT_MAX / 2)
            return file_error(vm, "Cannot get current directory", ".", error);
        size *= 2;
    }
}

static snakelet_status sys_location(snakelet_vm *vm, void *context)
{
    const struct invocation *invocation = (const struct invocation *)context;
    const char *path = invocation->script_path;
    size_t length;
    if (snakelet_top(vm) != 0)
        return SNAKELET_TYPE_ERROR;
    if (!path)
        return snakelet_push_none(vm);
    length = strlen(path);
    while (length && !path_separator(path[length - 1]))
        --length;
    if (length > 1 && !(length == 3 && has_drive_prefix(path, length)))
        --length;
    return snakelet_push_string(vm, path, length);
}

static snakelet_status sys_args(snakelet_vm *vm, void *context)
{
    const struct invocation *invocation = (const struct invocation *)context;
    int i;
    snakelet_status status;
    if (snakelet_top(vm) != 0)
        return SNAKELET_TYPE_ERROR;
    status = snakelet_push_table(vm);
    for (i = 0; status == SNAKELET_OK && i < invocation->argc; ++i)
        status = add_table_string(vm, 0, (size_t)i, invocation->argv[i]);
    return status;
}

static snakelet_status sys_env(snakelet_vm *vm, void *context)
{
    const char *name, *value;
    snakelet_status status;
    (void)context;
    if (snakelet_top(vm) != 1)
        return SNAKELET_TYPE_ERROR;
    status = path_argument(vm, 0, &name);
    if (status != SNAKELET_OK)
        return status;
    if (!*name || strchr(name, '='))
        return SNAKELET_VALUE_ERROR;
    value = getenv(name);
    return value ? snakelet_push_string(vm, value, strlen(value)) : snakelet_push_none(vm);
}

static snakelet_status sys_exit(snakelet_vm *vm, void *context)
{
    struct invocation *invocation = (struct invocation *)context;
    size_t count = snakelet_top(vm);
    double code = 0;
    if (count > 1 || (count == 1 && snakelet_number_at(vm, 0, &code) != SNAKELET_OK))
        return SNAKELET_TYPE_ERROR;
    if (!(code >= 0 && code <= 255) || code != (int)code)
        return SNAKELET_VALUE_ERROR;
    free(invocation->script_path);
    snakelet_close(vm);
    exit((int)code);
}

static snakelet_status load_module(snakelet_vm *vm, const char *name, void *context)
{
    const struct invocation *invocation = (const struct invocation *)context;
    const char *script = invocation->script_path;
    size_t directory = script ? strlen(script) : 0;
    size_t name_length = strlen(name);
    char *path;
    FILE *stream;
    struct input source = {NULL, 0, 0};
    int error;
    snakelet_status status;
    while (directory && !path_separator(script[directory - 1]))
        --directory;
    if (name_length > (size_t)-1 - 4 || directory > (size_t)-1 - name_length - 4)
        return SNAKELET_OUT_OF_MEMORY;
    path = (char *)malloc(directory + name_length + 4);
    if (!path)
        return SNAKELET_OUT_OF_MEMORY;
    if (directory)
        memcpy(path, script, directory);
    memcpy(path + directory, name, name_length);
    memcpy(path + directory + name_length, ".sn", 4);
    stream = fopen(path, "rb");
    if (!stream) {
        status = file_error(vm, "Cannot load module", path, errno);
    } else {
        errno = 0;
        error = read_input(stream, &source, 0) < 0 ? (errno ? errno : EIO) : 0;
        if (fclose(stream) != 0 && !error)
            error = errno ? errno : EIO;
        if (error == ENOMEM)
            status = SNAKELET_OUT_OF_MEMORY;
        else if (error)
            status = file_error(vm, "Cannot read module", path, error);
        else
            status = snakelet_push_string(vm, source.bytes ? source.bytes : "", source.length);
    }
    free(source.bytes);
    free(path);
    return status;
}

static snakelet_status register_snek(snakelet_vm *vm, struct invocation *invocation)
{
    static const struct {
        const char *name;
        snakelet_native_fn function;
    } functions[] = {
        {"accept", accept_input}, {"file_read", file_read}, {"file_write", file_write},
        {"file_append", file_append}, {"file_exists", file_exists}, {"file_list", file_list},
        {"file_mkdir", file_mkdir}, {"file_rename", file_rename}, {"file_remove", file_remove},
        {"path_join", path_join}, {"sys_cwd", sys_cwd}, {"sys_location", sys_location},
        {"sys_args", sys_args}, {"sys_env", sys_env}, {"sys_exit", sys_exit}
    };
    size_t i;
    snakelet_status status = snakelet_push_table(vm);
    for (i = 0; status == SNAKELET_OK && i < sizeof(functions) / sizeof(functions[0]); ++i) {
        status = snakelet_push_string(vm, functions[i].name, strlen(functions[i].name));
        if (status == SNAKELET_OK)
            status = snakelet_push_native(vm, functions[i].function, invocation);
        if (status == SNAKELET_OK)
            status = snakelet_set_key(vm, 0, 1, 2);
        if (status == SNAKELET_OK)
            snakelet_pop(vm, 2);
    }
    if (status == SNAKELET_OK) {
        status = snakelet_set_global(vm, "snek", 0);
        snakelet_pop(vm, 1);
    }
    return status;
}

static const char *error_kind(snakelet_status status)
{
    switch (status) {
    case SNAKELET_SYNTAX_ERROR: return "SyntaxError";
    case SNAKELET_NAME_ERROR: return "NameError";
    case SNAKELET_TYPE_ERROR: return "TypeError";
    case SNAKELET_VALUE_ERROR: return "ValueError";
    case SNAKELET_KEY_ERROR: return "KeyError";
    case SNAKELET_ZERO_DIVISION_ERROR: return "ZeroDivisionError";
    case SNAKELET_RUNTIME_ERROR: return "RuntimeError";
    case SNAKELET_OUT_OF_MEMORY: return "OutOfMemory";
    default: return "Error";
    }
}

static void report_error(snakelet_status status, const snakelet_error *error, const char *source)
{
    fflush(stdout);
    if (error->source[0])
        source = error->source;
    if (error->line)
        fprintf(stderr, "%s:%lu: %s: %s\n", source, (unsigned long)error->line,
                error_kind(status), error->message);
    else
        fprintf(stderr, "%s: %s: %s\n", source, error_kind(status), error->message);
}

static int run_file(snakelet_vm *vm, struct invocation *invocation)
{
    const char *path = invocation->script;
    struct input input = {NULL, 0, 0};
    int from_stdin = strcmp(path, "-") == 0;
    FILE *stream = from_stdin ? stdin : fopen(path, "rb");
    const char *name = from_stdin ? "<stdin>" : path;
    snakelet_error error;
    int read;
    snakelet_status status;
    if (!stream) {
        perror(path);
        return EXIT_FAILURE;
    }
    read = read_input(stream, &input, 0);
    if (!from_stdin && fclose(stream) != 0)
        read = -1;
    if (read < 0) {
        fprintf(stderr, "%s: could not read script\n", name);
        free(input.bytes);
        return EXIT_FAILURE;
    }
    if (!from_stdin) {
#ifdef _WIN32
        invocation->script_path = _fullpath(NULL, path, 0);
#else
        invocation->script_path = realpath(path, NULL);
#endif
        if (!invocation->script_path) {
            perror(path);
            free(input.bytes);
            return EXIT_FAILURE;
        }
    }
    status = snakelet_eval_named(vm, name, input.bytes ? input.bytes : "", input.length, &error);
    free(input.bytes);
    if (status != SNAKELET_OK) {
        report_error(status, &error, name);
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
    snakelet_status status = snakelet_eval_interactive(vm, entry->bytes, entry->length, &error);
    if (status != SNAKELET_OK)
        report_error(status, &error, "<stdin>");
    entry->length = 0;
}

static int run_repl(snakelet_vm *vm)
{
    struct input entry = {NULL, 0, 0};
    size_t start, end, content;
    const char *line;
    char date[11];
    int read;
    int success = 1;
    build_date(date);
    printf("Snakelet " SNEK_VERSION " (%s, %.5s)\n", date, __TIME__);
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
    struct invocation invocation;
    snakelet_vm *vm;
    int result;
    if (argc == 2 && strcmp(argv[1], "-v") == 0)
        return show_version();
    if (argc == 2 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        puts("Usage: snek [-v | script-file [args...]]\n"
             "Run without a file for the interactive prompt.\n"
             "Use - to run a script from standard input.\n"
             "Use -v to show the version and build time.");
        return EXIT_SUCCESS;
    }
    invocation.script = argc > 1 ? argv[1] : NULL;
    invocation.script_path = NULL;
    invocation.argc = argc > 2 ? argc - 2 : 0;
    invocation.argv = argc > 2 ? argv + 2 : NULL;
    vm = snakelet_open(write_output, stdout);
    if (!vm) {
        fputs("snek: could not open the interpreter\n", stderr);
        return EXIT_FAILURE;
    }
    if (register_snek(vm, &invocation) != SNAKELET_OK) {
        fputs("snek: could not register console functions\n", stderr);
        snakelet_close(vm);
        return EXIT_FAILURE;
    }
    snakelet_set_module_loader(vm, load_module, &invocation);
    result = invocation.script ? run_file(vm, &invocation) : run_repl(vm);
    free(invocation.script_path);
    snakelet_close(vm);
    if (fflush(stdout) != 0)
        return EXIT_FAILURE;
    return result;
}
