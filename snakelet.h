#ifndef SNAKELET_H
#define SNAKELET_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum snakelet_status {
    SNAKELET_OK,
    SNAKELET_SYNTAX_ERROR,
    SNAKELET_NAME_ERROR,
    SNAKELET_TYPE_ERROR,
    SNAKELET_VALUE_ERROR,
    SNAKELET_KEY_ERROR,
    SNAKELET_ZERO_DIVISION_ERROR,
    SNAKELET_RUNTIME_ERROR,
    SNAKELET_OUT_OF_MEMORY
} snakelet_status;

typedef struct snakelet_error {
    size_t line;
    const char *message;
    char detail[256];
    char source[128];
} snakelet_error;

/* Return zero on success. The bytes are borrowed for the duration of the call.
 * A single print can write several chunks. */
typedef int (*snakelet_write_fn)(void *context, const char *bytes, size_t length);

typedef struct snakelet_vm snakelet_vm;
typedef struct snakelet_ref snakelet_ref;

/* Reallocate a block, like realloc. A NULL block starts an allocation. A
 * zero new size frees the block and must return NULL. On a failed resize,
 * return NULL and leave the old block intact. Blocks must be aligned as
 * for malloc. The host must keep the context alive until snakelet_close. */
typedef void *(*snakelet_alloc_fn)(void *context, void *block,
                                   size_t old_size, size_t new_size);

typedef enum snakelet_type {
    SNAKELET_NONE, SNAKELET_BOOL, SNAKELET_NUMBER, SNAKELET_STRING,
    SNAKELET_TABLE, SNAKELET_FUNCTION, SNAKELET_HANDLE
} snakelet_type;

/* Each native function gets its own stack window. Arguments start at index
 * zero. Leave the arguments in place and push one result to return a value,
 * or leave the stack alone to return None. An error status can be returned
 * with a message string on top of the arguments. Exhaustion of memory
 * goes directly to the host. */
typedef snakelet_status (*snakelet_native_fn)(snakelet_vm *vm, void *context);

/* Push the module source string and return SNAKELET_OK. Return an error
 * status for an unavailable module, with an optional message on the stack. */
typedef snakelet_status (*snakelet_module_loader)(snakelet_vm *vm, const char *name,
                                                  void *context);
void snakelet_set_module_loader(snakelet_vm *vm, snakelet_module_loader loader, void *context);

snakelet_vm *snakelet_open(snakelet_write_fn write, void *context);
snakelet_vm *snakelet_open_with_allocator(snakelet_write_fn write, void *context,
                                         snakelet_alloc_fn allocate, void *alloc_context);
void snakelet_close(snakelet_vm *vm);
void snakelet_collect(snakelet_vm *vm);
snakelet_status snakelet_eval(snakelet_vm *vm, const char *source, size_t length,
                              snakelet_error *error);
snakelet_status snakelet_eval_named(snakelet_vm *vm, const char *name,
                                    const char *source, size_t length, snakelet_error *error);
/* Evaluate one interactive entry. Top-level locals persist between entries.
 * Top-level expression results other than None go to the output callback. */
snakelet_status snakelet_eval_interactive(snakelet_vm *vm, const char *source,
                                          size_t length, snakelet_error *error);

/* When calling from C, place the function below its arguments on the stack.
 * Success replaces them with one result. Failure preserves the stack. */
snakelet_status snakelet_call(snakelet_vm *vm, size_t arguments, snakelet_error *error);
size_t snakelet_top(const snakelet_vm *vm);
snakelet_status snakelet_pop(snakelet_vm *vm, size_t count);
snakelet_status snakelet_type_at(const snakelet_vm *vm, size_t index, snakelet_type *type);
snakelet_status snakelet_number_at(const snakelet_vm *vm, size_t index, double *number);
snakelet_status snakelet_bool_at(const snakelet_vm *vm, size_t index, int *boolean);
snakelet_status snakelet_string_at(const snakelet_vm *vm, size_t index,
                                   const char **bytes, size_t *length);
snakelet_status snakelet_handle_at(const snakelet_vm *vm, size_t index, void **handle);
snakelet_status snakelet_push_none(snakelet_vm *vm);
snakelet_status snakelet_push_copy(snakelet_vm *vm, size_t index);
snakelet_status snakelet_push_bool(snakelet_vm *vm, int boolean);
snakelet_status snakelet_push_number(snakelet_vm *vm, double number);
snakelet_status snakelet_push_string(snakelet_vm *vm, const char *bytes, size_t length);
snakelet_status snakelet_push_handle(snakelet_vm *vm, void *handle);
snakelet_status snakelet_push_native(snakelet_vm *vm, snakelet_native_fn native, void *context);
snakelet_status snakelet_push_table(snakelet_vm *vm);

/* Both reads push one value. set_global and set_key use stack values
 * without popping them. A missing key returns SNAKELET_KEY_ERROR. */
snakelet_status snakelet_get_global(snakelet_vm *vm, const char *name);
snakelet_status snakelet_set_global(snakelet_vm *vm, const char *name, size_t index);
snakelet_status snakelet_get_key(snakelet_vm *vm, size_t table, size_t key);
snakelet_status snakelet_set_key(snakelet_vm *vm, size_t table, size_t key, size_t value);

/* References belong to one VM and remain valid until released or closed.
 * Keep a string on the stack or retained while using its borrowed bytes. */
snakelet_status snakelet_retain(snakelet_vm *vm, size_t index, snakelet_ref **reference);
snakelet_status snakelet_push_ref(snakelet_vm *vm, const snakelet_ref *reference);
void snakelet_release(snakelet_vm *vm, snakelet_ref *reference);

/* Run an independent script from a memory buffer. The buffer need not end in
 * a NUL. All script memory is released before returning. On failure, error
 * (if supplied) receives a 1-based line and a message. User messages longer
 * than detail are truncated in the host diagnostic. Line 0 means there is
 * no source location. Keep the error struct alive while using its message. */
snakelet_status snakelet_run(const char *source, size_t length,
                             snakelet_write_fn write, void *context,
                             snakelet_error *error);

#ifdef __cplusplus
}
#endif
#endif

#if defined(SNAKELET_IMPLEMENTATION) && !defined(SNAKELET_IMPLEMENTED)
#define SNAKELET_IMPLEMENTED

#include <errno.h>
#include <float.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SK_MAX_DEPTH 64
#define SK_MAX_ARGUMENTS 32
#define SK_MAX_INTEGER 9007199254740991.0

typedef union sk_allocation sk_allocation;
typedef struct sk_program sk_program;

typedef struct sk_text {
    const char *bytes;
    size_t length;
    sk_allocation *owner;
} sk_text;

typedef enum sk_token_kind {
    SK_EOF, SK_LINE, SK_INDENT, SK_DEDENT,
    SK_NAME, SK_NUMBER, SK_STRING, SK_NONE, SK_TRUE, SK_FALSE,
    SK_LOCAL, SK_DEF, SK_RETURN, SK_IF, SK_ELSE, SK_WHILE, SK_FOR, SK_IN, SK_DEL,
    SK_TRY, SK_EXCEPT, SK_FINALLY, SK_RAISE, SK_AS,
    SK_AND, SK_OR, SK_NOT, SK_NOT_IN, SK_USING, SK_NOOP,
    SK_LPAREN, SK_RPAREN, SK_LBRACKET, SK_RBRACKET, SK_COLON, SK_COMMA, SK_DOT,
    SK_ASSIGN, SK_EQ, SK_NE, SK_LT, SK_LE, SK_GT, SK_GE,
    SK_PLUS, SK_MINUS, SK_STAR, SK_SLASH, SK_PERCENT
} sk_token_kind;

typedef struct sk_token {
    sk_token_kind kind;
    sk_text text;
    size_t line;
} sk_token;

typedef struct sk_expr sk_expr;
typedef struct sk_stmt sk_stmt;
typedef struct sk_table sk_table;
typedef struct sk_function sk_function;
typedef struct sk_binding sk_binding;
typedef struct sk_handler sk_handler;
typedef struct sk_code sk_code;
typedef struct sk_parameter sk_parameter;

typedef struct sk_fault {
    snakelet_status status;
    size_t line;
    sk_text message;
    sk_program *program;
} sk_fault;

typedef enum sk_type {
    SK_VALUE_NONE, SK_VALUE_BOOL, SK_VALUE_NUMBER, SK_VALUE_STRING,
    SK_VALUE_TABLE, SK_VALUE_FUNCTION, SK_VALUE_LEN, SK_VALUE_PRINT, SK_VALUE_KEYS,
    SK_VALUE_STR, SK_VALUE_TO_NUMBER, SK_VALUE_TYPE, SK_VALUE_SUBSTR,
    SK_VALUE_FIND, SK_VALUE_SPLIT, SK_VALUE_JOIN, SK_VALUE_REPLACE, SK_VALUE_TRIM,
    SK_VALUE_MIN, SK_VALUE_MAX, SK_VALUE_ABS, SK_VALUE_FLOOR, SK_VALUE_CEIL,
    SK_VALUE_SQRT, SK_VALUE_SIN, SK_VALUE_COS, SK_VALUE_ATAN2,
    SK_VALUE_HANDLE, SK_VALUE_NATIVE
} sk_type;

typedef struct sk_value {
    sk_type type;
    union {
        double number;
        sk_text string;
        sk_table *table;
        sk_function *function;
        void *handle;
        struct {
            snakelet_native_fn call;
            void *context;
        } native;
    } as;
} sk_value;

struct snakelet_ref {
    sk_value value;
    snakelet_ref *next;
};

/* A closure keeps the binding chain visible at its definition. Declarations
 * add links to the chain and assignments change the value in a link. */
struct sk_binding {
    sk_text name;
    sk_value value;
    sk_binding *outer;
};

struct sk_function {
    const sk_code *code;
    sk_binding *locals;
    sk_program *program;
    sk_value *defaults;
};

typedef struct sk_entry {
    sk_value key;
    sk_value value;
} sk_entry;

struct sk_table {
    sk_entry *entries;
    size_t count;
    size_t capacity;
};

typedef enum sk_expr_kind {
    SK_LITERAL, SK_VARIABLE, SK_TABLE, SK_INDEX, SK_CALL, SK_UNARY, SK_BINARY
} sk_expr_kind;

struct sk_expr {
    sk_expr_kind kind;
    size_t line;
    sk_expr *next;
    union {
        sk_value literal;
        sk_text name;
        sk_expr *items;
        struct {
            sk_expr *object;
            sk_expr *key;
        } index;
        struct {
            sk_expr *function;
            sk_expr *arguments;
        } call;
        struct {
            sk_token_kind op;
            sk_expr *left;
            sk_expr *right;
        } operation;
    } as;
};

struct sk_parameter {
    sk_text name;
    sk_expr *fallback;
    sk_parameter *next;
};

typedef enum sk_stmt_kind {
    SK_LET, SK_SET, SK_DELETE, SK_DO_CALL, SK_BRANCH, SK_WHILE_LOOP, SK_FOR_LOOP,
    SK_DEFINE, SK_GIVE, SK_TRY_BLOCK, SK_THROW, SK_SHOW, SK_IMPORT, SK_DO_NOTHING
} sk_stmt_kind;

struct sk_handler {
    snakelet_status kind;
    sk_text name;
    sk_stmt *body;
    sk_handler *next;
};

struct sk_stmt {
    sk_stmt_kind kind;
    size_t line;
    sk_stmt *next;
    union {
        struct {
            sk_text name;
            sk_expr *value;
        } local;
        struct {
            sk_expr *target;
            sk_expr *value;
        } assignment;
        sk_expr *expression;
        sk_text module;
        struct {
            sk_expr *condition;
            sk_stmt *yes;
            sk_stmt *no;
        } branch;
        struct {
            sk_expr *condition;
            sk_stmt *body;
        } loop;
        struct {
            sk_text name;
            sk_expr *collection;
            sk_expr *start;
            sk_expr *stop;
            sk_expr *step;
            sk_stmt *body;
            int local;
        } for_loop;
        struct {
            sk_text name;
            sk_parameter *parameters;
            sk_stmt *body;
            int local;
        } definition;
        struct {
            sk_stmt *body;
            sk_handler *handlers;
            sk_stmt *cleanup;
        } attempt;
    } as;
};

typedef enum sk_heap_kind {
    SK_HEAP_BYTES, SK_HEAP_TABLE, SK_HEAP_BINDING, SK_HEAP_FUNCTION, SK_HEAP_PROGRAM
} sk_heap_kind;

union sk_allocation {
    struct {
        sk_allocation *next;
        sk_allocation *gray;
        size_t size;
        sk_heap_kind kind;
        int marked;
    } header;
    sk_value value;
    sk_stmt statement;
    sk_expr expression;
    sk_entry entry;
    sk_table table;
    sk_binding binding;
    sk_function function;
    sk_handler handler;
};

struct sk_program {
    sk_allocation *storage;
    sk_allocation *syntax;
    const char *name;
    sk_table *globals;
};

typedef struct sk_import_frame {
    struct sk_import_frame *previous;
    sk_text name;
} sk_import_frame;

/* Execution uses C stack frames. These records tell the collector which of
 * their values, locals and programs must survive a collection. */
typedef struct sk_roots {
    struct sk_roots *previous;
    const sk_value *values;
    size_t count;
    sk_binding *locals;
    sk_program *program;
    const sk_fault *fault;
} sk_roots;

struct snakelet_vm {
    jmp_buf *failure;
    jmp_buf *script_handler;
    sk_fault fault;
    const sk_fault *caught_fault;
    snakelet_write_fn write;
    void *context;
    snakelet_alloc_fn allocate;
    void *alloc_context;
    sk_allocation *allocations;
    size_t heap_bytes;
    size_t collect_at;
    sk_roots *roots;
    sk_program *program;
    sk_table globals;
    sk_table host_globals;
    sk_table modules;
    snakelet_module_loader module_loader;
    void *module_context;
    sk_import_frame *imports;
    sk_binding *interactive_locals;
    sk_value *stack;
    size_t stack_count;
    size_t stack_capacity;
    size_t stack_base;
    snakelet_ref *references;
    unsigned int call_depth;
};
typedef snakelet_vm sk_vm;

typedef struct sk_parser {
    sk_vm *vm;
    sk_program *program;
    const char *cursor;
    const char *end;
    size_t line;
    size_t indents[SK_MAX_DEPTH];
    unsigned int indent;
    unsigned int block_depth;
    unsigned int handler_depth;
    int at_line_start;
    int interactive;
    sk_token token;
} sk_parser;

static void sk_throw(sk_vm *vm, sk_fault fault)
{
    vm->fault = fault;
    if (vm->script_handler && fault.status != SNAKELET_OUT_OF_MEMORY)
        longjmp(*vm->script_handler, 1);
    longjmp(*vm->failure, 1);
}

static void sk_fail(sk_vm *vm, snakelet_status status, size_t line,
                    const char *message)
{
    sk_fault fault;
    fault.status = status;
    fault.line = line;
    fault.message.bytes = message;
    fault.message.length = strlen(message);
    fault.message.owner = NULL;
    fault.program = vm->program;
    sk_throw(vm, fault);
}

static sk_allocation *sk_new_allocation(sk_vm *vm, size_t size, size_t line)
{
    sk_allocation *allocation;
    if (size > (size_t)-1 - sizeof(*allocation))
        sk_fail(vm, SNAKELET_OUT_OF_MEMORY, line, "Out of memory");
    size += sizeof(*allocation);
    if (size > (size_t)-1 - vm->heap_bytes)
        sk_fail(vm, SNAKELET_OUT_OF_MEMORY, line, "Out of memory");
    allocation = (sk_allocation *)vm->allocate(vm->alloc_context, NULL, 0, size);
    if (allocation == NULL) {
        sk_fail(vm, SNAKELET_OUT_OF_MEMORY, line, "Out of memory");
        return NULL;
    }
    allocation->header.size = size;
    vm->heap_bytes += size;
    return allocation;
}

static void *sk_allocate(sk_vm *vm, size_t size, size_t line, sk_heap_kind kind)
{
    sk_allocation *allocation = sk_new_allocation(vm, size, line);
    allocation->header.kind = kind;
    allocation->header.marked = 0;
    allocation->header.next = vm->allocations;
    vm->allocations = allocation;
    return allocation + 1;
}

static char *sk_alloc_text(sk_vm *vm, sk_text *text, size_t length, size_t line)
{
    char *copy = (char *)sk_allocate(vm, length ? length : 1, line, SK_HEAP_BYTES);
    text->owner = (sk_allocation *)copy - 1;
    text->bytes = copy;
    text->length = length;
    return copy;
}

static sk_text sk_copy_text(sk_vm *vm, const char *bytes, size_t length)
{
    sk_text text;
    char *copy = sk_alloc_text(vm, &text, length, 0);
    memcpy(copy, bytes, length);
    return text;
}

static void *sk_program_alloc(sk_vm *vm, sk_allocation **storage,
                              size_t size, size_t line)
{
    sk_allocation *allocation = sk_new_allocation(vm, size, line);
    allocation->header.next = *storage;
    *storage = allocation;
    return allocation + 1;
}

static void *sk_parse_alloc(sk_parser *p, size_t size, size_t line)
{
    return sk_program_alloc(p->vm, &p->program->syntax, size, line);
}

static void sk_push_roots(sk_vm *vm, sk_roots *roots)
{
    memset(roots, 0, sizeof(*roots));
    roots->previous = vm->roots;
    vm->roots = roots;
}

static void sk_mark_defaults(sk_allocation **gray, const sk_function *function);

static void sk_mark(sk_allocation **gray, sk_allocation *allocation)
{
    if (allocation && !allocation->header.marked) {
        allocation->header.marked = 1;
        allocation->header.gray = *gray;
        *gray = allocation;
    }
}

static void sk_mark_object(sk_allocation **gray, const void *object)
{
    if (object)
        sk_mark(gray, (sk_allocation *)object - 1);
}

static void sk_mark_value(sk_allocation **gray, sk_value value)
{
    switch (value.type) {
    case SK_VALUE_STRING: sk_mark(gray, value.as.string.owner); break;
    case SK_VALUE_TABLE: sk_mark_object(gray, value.as.table); break;
    case SK_VALUE_FUNCTION: sk_mark_object(gray, value.as.function); break;
    default: break;
    }
}

static void sk_mark_table(sk_allocation **gray, const sk_table *table)
{
    size_t i;
    sk_mark_object(gray, table->entries);
    for (i = 0; i < table->count; ++i) {
        sk_mark_value(gray, table->entries[i].key);
        sk_mark_value(gray, table->entries[i].value);
    }
}

static void sk_free_block(sk_vm *vm, sk_allocation *allocation)
{
    vm->heap_bytes -= allocation->header.size;
    vm->allocate(vm->alloc_context, allocation, allocation->header.size, 0);
}

static void sk_free_blocks(sk_vm *vm, sk_allocation **list)
{
    sk_allocation *part;
    while (*list) {
        part = *list;
        *list = part->header.next;
        sk_free_block(vm, part);
    }
}

static void sk_free_allocation(sk_vm *vm, sk_allocation *allocation)
{
    sk_program *program;
    if (allocation->header.kind == SK_HEAP_PROGRAM) {
        program = (sk_program *)(allocation + 1);
        sk_free_blocks(vm, &program->syntax);
        sk_free_blocks(vm, &program->storage);
    }
    sk_free_block(vm, allocation);
}

void snakelet_collect(snakelet_vm *vm)
{
    sk_allocation *gray = NULL;
    sk_allocation *allocation;
    sk_allocation **link;
    const sk_roots *roots;
    const snakelet_ref *ref;
    const sk_binding *binding;
    const sk_function *function;
    size_t i;
    sk_mark_table(&gray, &vm->globals);
    sk_mark_table(&gray, &vm->host_globals);
    sk_mark_table(&gray, &vm->modules);
    sk_mark_object(&gray, vm->interactive_locals);
    sk_mark_object(&gray, vm->program);
    for (i = 0; i < vm->stack_count; ++i)
        sk_mark_value(&gray, vm->stack[i]);
    for (ref = vm->references; ref; ref = ref->next)
        sk_mark_value(&gray, ref->value);
    if (vm->caught_fault)
        sk_mark(&gray, vm->caught_fault->message.owner);
    if (vm->caught_fault)
        sk_mark_object(&gray, vm->caught_fault->program);
    for (roots = vm->roots; roots; roots = roots->previous) {
        sk_mark_object(&gray, roots->locals);
        sk_mark_object(&gray, roots->program);
        if (roots->fault) {
            sk_mark(&gray, roots->fault->message.owner);
            sk_mark_object(&gray, roots->fault->program);
        }
        for (i = 0; i < roots->count; ++i)
            sk_mark_value(&gray, roots->values[i]);
    }
    /* The work list lives in the objects. Even an allocation failure can
     * trigger collection, and deep or cyclic tables use no C call stack. */
    while (gray) {
        allocation = gray;
        gray = allocation->header.gray;
        switch (allocation->header.kind) {
        case SK_HEAP_TABLE:
            sk_mark_table(&gray, (sk_table *)(allocation + 1));
            break;
        case SK_HEAP_BINDING:
            binding = (sk_binding *)(allocation + 1);
            sk_mark(&gray, binding->name.owner);
            sk_mark_value(&gray, binding->value);
            sk_mark_object(&gray, binding->outer);
            break;
        case SK_HEAP_FUNCTION:
            function = (sk_function *)(allocation + 1);
            sk_mark_object(&gray, function->program);
            sk_mark_object(&gray, function->locals);
            sk_mark_defaults(&gray, function);
            break;
        case SK_HEAP_PROGRAM:
            sk_mark_object(&gray, ((sk_program *)(allocation + 1))->globals);
            break;
        default: break;
        }
    }
    for (link = &vm->allocations; *link;) {
        allocation = *link;
        if (allocation->header.marked) {
            allocation->header.marked = 0;
            link = &allocation->header.next;
        } else {
            *link = allocation->header.next;
            sk_free_allocation(vm, allocation);
        }
    }
    vm->collect_at = vm->heap_bytes > (size_t)-1 / 2 ? (size_t)-1 : vm->heap_bytes * 2;
    if (vm->collect_at < 32768u)
        vm->collect_at = 32768u;
}

static void sk_collect_if_needed(sk_vm *vm)
{
    if (vm->heap_bytes >= vm->collect_at)
        snakelet_collect(vm);
}

static sk_value sk_none(void)
{
    sk_value value;
    value.type = SK_VALUE_NONE;
    value.as.number = 0;
    return value;
}

static sk_value sk_numeric(sk_type type, double number)
{
    sk_value value;
    value.type = type;
    value.as.number = number;
    return value;
}

static sk_value sk_string(sk_text text)
{
    sk_value value;
    value.type = SK_VALUE_STRING;
    value.as.string = text;
    return value;
}

static sk_text sk_static_text(const char *bytes)
{
    sk_text text;
    text.bytes = bytes;
    text.length = strlen(bytes);
    text.owner = NULL;
    return text;
}

static int sk_text_equal(sk_text a, sk_text b)
{
    return a.length == b.length && memcmp(a.bytes, b.bytes, a.length) == 0;
}

static int sk_word(sk_text word, const char *literal)
{
    size_t length = strlen(literal);
    return word.length == length && memcmp(word.bytes, literal, length) == 0;
}

static void sk_fail_parts(sk_vm *vm, snakelet_status status, size_t line,
                          const char *first, const char *second, const char *third,
                          const char *fourth, const char *fifth, const char *sixth)
{
    sk_fault fault;
    const char *parts[6];
    char *output;
    size_t length = 0, count, i;
    parts[0] = first;
    parts[1] = second;
    parts[2] = third;
    parts[3] = fourth;
    parts[4] = fifth;
    parts[5] = sixth;
    for (i = 0; i < 6 && parts[i]; ++i) {
        count = strlen(parts[i]);
        if (count > (size_t)-1 - length)
            sk_fail(vm, SNAKELET_OUT_OF_MEMORY, line, "Out of memory");
        length += count;
    }
    output = sk_alloc_text(vm, &fault.message, length, line);
    for (i = 0; i < 6 && parts[i]; ++i) {
        count = strlen(parts[i]);
        memcpy(output, parts[i], count);
        output += count;
    }
    fault.status = status;
    fault.line = line;
    fault.program = vm->program;
    sk_throw(vm, fault);
}

#define SK_PREVIEW_SIZE (40 * 4 + 6)

static size_t sk_utf8_width(const unsigned char *bytes, size_t remaining);

static const char *sk_quote(sk_text text, char *buffer)
{
    static const char hex[] = "0123456789abcdef";
    const unsigned char *bytes = (const unsigned char *)text.bytes;
    char *out = buffer;
    size_t offset = 0, count, width;
    unsigned char c;
    *out++ = '\'';
    for (count = 0; offset < text.length && count < 40; ++count, offset += width) {
        c = bytes[offset];
        width = sk_utf8_width(bytes + offset, text.length - offset);
        if (c == '\'' || c == '\\') {
            *out++ = '\\';
            *out++ = (char)c;
        } else if (c == '\n' || c == '\r' || c == '\t') {
            *out++ = '\\';
            *out++ = c == '\n' ? 'n' : c == '\r' ? 'r' : 't';
        } else if (c < 32 || c == 127 || (c >= 128 && width == 1)) {
            *out++ = '\\';
            *out++ = 'x';
            *out++ = hex[c >> 4];
            *out++ = hex[c & 15];
        } else {
            memcpy(out, bytes + offset, width);
            out += width;
        }
    }
    if (offset < text.length) {
        memcpy(out, "...", 3);
        out += 3;
    }
    *out++ = '\'';
    *out = '\0';
    return buffer;
}

static const char *sk_found(sk_token token, char *preview)
{
    switch (token.kind) {
    case SK_LINE: return "end of line";
    case SK_EOF: return "end of input";
    case SK_INDENT: return "an indented line";
    case SK_DEDENT: return "the end of the block";
    case SK_STRING: return "a string literal";
    default: return sk_quote(token.text, preview);
    }
}

static void sk_expected(sk_parser *p, sk_token token, const char *message)
{
    char preview[SK_PREVIEW_SIZE];
    sk_fail_parts(p->vm, SNAKELET_SYNTAX_ERROR, token.line, message, ", found ",
                  sk_found(token, preview), NULL, NULL, NULL);
}

static char *sk_count_text(size_t count, char *end)
{
    *--end = '\0';
    do {
        *--end = (char)('0' + count % 10);
        count /= 10;
    } while (count);
    return end;
}

static void sk_check_arity(sk_vm *vm, size_t line, sk_text name,
                           size_t minimum, size_t maximum, size_t count)
{
    char preview[SK_PREVIEW_SIZE];
    char low[sizeof(size_t) * CHAR_BIT + 1], high[sizeof(size_t) * CHAR_BIT + 1];
    char actual[sizeof(size_t) * CHAR_BIT + 1];
    char expected[2 * sizeof(size_t) * CHAR_BIT + sizeof("at least  to ")];
    if (count >= minimum && count <= maximum)
        return;
    expected[0] = '\0';
    if (maximum == (size_t)-1)
        strcpy(expected, "at least ");
    strcat(expected, sk_count_text(minimum, low + sizeof(low)));
    if (minimum != maximum && maximum != (size_t)-1) {
        strcat(expected, " to ");
        strcat(expected, sk_count_text(maximum, high + sizeof(high)));
    }
    sk_fail_parts(vm, SNAKELET_TYPE_ERROR, line, "Function ", sk_quote(name, preview),
                  " takes ", expected, minimum == 1 && maximum == 1 ? " argument, got " :
                  " arguments, got ", sk_count_text(count, actual + sizeof(actual)));
}

static int sk_digit(char c)
{
    return c >= '0' && c <= '9';
}

static int sk_letter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static sk_token_kind sk_keyword(sk_text word)
{
    static const struct {
        const char *word;
        sk_token_kind kind;
    } keywords[] = {
        {"None", SK_NONE}, {"none", SK_NONE}, {"True", SK_TRUE},
        {"true", SK_TRUE}, {"False", SK_FALSE}, {"false", SK_FALSE},
        {"local", SK_LOCAL}, {"def", SK_DEF}, {"return", SK_RETURN},
        {"if", SK_IF}, {"else", SK_ELSE}, {"while", SK_WHILE},
        {"for", SK_FOR}, {"in", SK_IN},
        {"try", SK_TRY}, {"except", SK_EXCEPT}, {"finally", SK_FINALLY},
        {"raise", SK_RAISE}, {"as", SK_AS}, {"using", SK_USING}, {"noop", SK_NOOP},
        {"del", SK_DEL}, {"and", SK_AND}, {"or", SK_OR}, {"not", SK_NOT}
    };
    size_t i;
    for (i = 0; i < sizeof(keywords) / sizeof(keywords[0]); ++i) {
        if (sk_word(word, keywords[i].word))
            return keywords[i].kind;
    }
    return SK_NAME;
}

static int sk_newline(char c)
{
    return c == '\n' || c == '\r';
}

static void sk_emit(sk_parser *p, sk_token_kind kind, const char *start)
{
    p->token.kind = kind;
    p->token.text.owner = (sk_allocation *)p->program - 1;
    p->token.text.bytes = start;
    p->token.text.length = (size_t)(p->cursor - start);
    p->token.line = p->line;
}

static void sk_skip_comment(sk_parser *p)
{
    while (p->cursor < p->end && !sk_newline(*p->cursor))
        ++p->cursor;
}

static void sk_advance(sk_parser *p)
{
    const char *start;
    char preview[SK_PREVIEW_SIZE];
    sk_text unexpected;
    size_t spaces;
    char c;
    int equal;
    sk_token_kind kind;

    /* Blank and comment-only lines do not affect the indentation stack. */
    while (p->at_line_start && p->cursor < p->end) {
        start = p->cursor;
        while (p->cursor < p->end && *p->cursor == ' ')
            ++p->cursor;
        spaces = (size_t)(p->cursor - start);
        if (p->cursor == p->end)
            break;
        if (*p->cursor == '\t')
            sk_fail(p->vm, SNAKELET_SYNTAX_ERROR, p->line, "Tab in indentation. Use spaces");
        if (*p->cursor == '#')
            sk_skip_comment(p);
        if (p->cursor == p->end)
            break;
        if (sk_newline(*p->cursor)) {
            c = *p->cursor++;
            if (c == '\r' && p->cursor < p->end && *p->cursor == '\n')
                ++p->cursor;
            ++p->line;
            continue;
        }
        if (spaces > p->indents[p->indent]) {
            if (p->indent + 1 == SK_MAX_DEPTH)
                sk_fail(p->vm, SNAKELET_SYNTAX_ERROR, p->line, "Blocks are nested too deeply");
            p->indents[++p->indent] = spaces;
            p->at_line_start = 0;
            sk_emit(p, SK_INDENT, start);
            return;
        }
        if (spaces < p->indents[p->indent]) {
            --p->indent;
            if (spaces > p->indents[p->indent])
                sk_fail(p->vm, SNAKELET_SYNTAX_ERROR, p->line, "Indentation does not match an outer block");
            p->cursor = start;
            sk_emit(p, SK_DEDENT, start);
            return;
        }
        p->at_line_start = 0;
    }

    while (p->cursor < p->end && (*p->cursor == ' ' || *p->cursor == '\t'))
        ++p->cursor;
    if (p->cursor < p->end && *p->cursor == '#')
        sk_skip_comment(p);
    start = p->cursor;
    if (p->cursor == p->end) {
        if (!p->at_line_start) {
            p->at_line_start = 1;
            sk_emit(p, SK_LINE, start);
        } else if (p->indent != 0) {
            --p->indent;
            sk_emit(p, SK_DEDENT, start);
        } else {
            sk_emit(p, SK_EOF, start);
        }
        return;
    }

    c = *p->cursor++;
    if (sk_newline(c)) {
        if (c == '\r' && p->cursor < p->end && *p->cursor == '\n')
            ++p->cursor;
        sk_emit(p, SK_LINE, start);
        ++p->line;
        p->at_line_start = 1;
        return;
    }
    if (sk_letter(c)) {
        while (p->cursor < p->end && (sk_letter(*p->cursor) || sk_digit(*p->cursor)))
            ++p->cursor;
        sk_emit(p, SK_NAME, start);
        p->token.kind = sk_keyword(p->token.text);
        return;
    }
    if (sk_digit(c)) {
        while (p->cursor < p->end && sk_digit(*p->cursor))
            ++p->cursor;
        if (p->end - p->cursor >= 2 && p->cursor[0] == '.' && sk_digit(p->cursor[1])) {
            ++p->cursor;
            while (p->cursor < p->end && sk_digit(*p->cursor))
                ++p->cursor;
        }
        sk_emit(p, SK_NUMBER, start);
        return;
    }
    if (c == '"' || c == '\'') {
        while (p->cursor < p->end && !sk_newline(*p->cursor) && *p->cursor != c) {
            if (*p->cursor++ == '\\' && p->cursor < p->end && !sk_newline(*p->cursor))
                ++p->cursor;
        }
        if (p->cursor == p->end || *p->cursor != c)
            sk_fail(p->vm, SNAKELET_SYNTAX_ERROR, p->line, "Unterminated string");
        ++p->cursor;
        sk_emit(p, SK_STRING, start);
        return;
    }
    equal = p->cursor < p->end && *p->cursor == '=';
    switch (c) {
    case '(': kind = SK_LPAREN; break;
    case ')': kind = SK_RPAREN; break;
    case '[': kind = SK_LBRACKET; break;
    case ']': kind = SK_RBRACKET; break;
    case ':': kind = SK_COLON; break;
    case ',': kind = SK_COMMA; break;
    case '.': kind = SK_DOT; break;
    case '+': kind = SK_PLUS; break;
    case '-': kind = SK_MINUS; break;
    case '*': kind = SK_STAR; break;
    case '/': kind = SK_SLASH; break;
    case '%': kind = SK_PERCENT; break;
    case '=': kind = equal ? SK_EQ : SK_ASSIGN; p->cursor += equal; break;
    case '<': kind = equal ? SK_LE : SK_LT; p->cursor += equal; break;
    case '>': kind = equal ? SK_GE : SK_GT; p->cursor += equal; break;
    case '!':
        if (!equal)
            sk_fail(p->vm, SNAKELET_SYNTAX_ERROR, p->line, "Use '!=' for inequality");
        kind = SK_NE;
        ++p->cursor;
        break;
    default:
        unexpected.bytes = start;
        unexpected.length = sk_utf8_width((const unsigned char *)start, (size_t)(p->end - start));
        unexpected.owner = NULL;
        sk_fail_parts(p->vm, SNAKELET_SYNTAX_ERROR, p->line, "Unexpected character ",
                      sk_quote(unexpected, preview), NULL, NULL, NULL, NULL);
        return;
    }
    sk_emit(p, kind, start);
}

static int sk_accept(sk_parser *p, sk_token_kind kind)
{
    if (p->token.kind != kind)
        return 0;
    sk_advance(p);
    return 1;
}

static sk_token sk_expect(sk_parser *p, sk_token_kind kind, const char *message)
{
    sk_token token = p->token;
    if (!sk_accept(p, kind))
        sk_expected(p, token, message);
    return token;
}

static sk_expr *sk_expression(sk_parser *p, int minimum, unsigned int depth);
static sk_stmt *sk_parse_statements(sk_parser *p);

static sk_expr *sk_new_expr(sk_parser *p, sk_expr_kind kind, size_t line)
{
    sk_expr *expr = (sk_expr *)sk_parse_alloc(p, sizeof(*expr), line);
    expr->kind = kind;
    expr->line = line;
    expr->next = NULL;
    return expr;
}

static sk_expr *sk_literal(sk_parser *p, sk_value value, size_t line)
{
    sk_expr *expr = sk_new_expr(p, SK_LITERAL, line);
    expr->as.literal = value;
    return expr;
}

static sk_value sk_read_number(sk_parser *p, sk_token token)
{
    const char *end = token.text.bytes + token.text.length;
    const char *digit = token.text.bytes;
    double number = 0;
    double place = 1;
    while (digit < end && *digit != '.') {
        if (number >= DBL_MAX / 10)
            sk_fail(p->vm, SNAKELET_VALUE_ERROR, token.line, "Number is too large");
        number = number * 10 + (*digit++ - '0');
    }
    if (digit < end)
        ++digit;
    while (digit < end) {
        place *= 0.1;
        number += (*digit++ - '0') * place;
    }
    return sk_numeric(SK_VALUE_NUMBER, number);
}

static sk_value sk_read_string(sk_parser *p, sk_token token)
{
    const char *from = token.text.bytes + 1;
    const char *end = token.text.bytes + token.text.length - 1;
    char *buffer = (char *)sk_program_alloc(p->vm, &p->program->storage,
                                            token.text.length, token.line);
    char *out = buffer;
    char c;
    sk_text text;
    char preview[SK_PREVIEW_SIZE];
    while (from < end) {
        c = *from++;
        if (c == '\\') {
            c = *from++;
            switch (c) {
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            case '\'': case '"': case '\\': break;
            default:
                text.bytes = from - 1;
                text.length = sk_utf8_width((const unsigned char *)text.bytes, (size_t)(end - text.bytes));
                text.owner = token.text.owner;
                sk_fail_parts(p->vm, SNAKELET_SYNTAX_ERROR, token.line, "Unknown string escape for ",
                              sk_quote(text, preview), NULL, NULL, NULL, NULL);
            }
        }
        *out++ = c;
    }
    text.owner = (sk_allocation *)p->program - 1;
    text.bytes = buffer;
    text.length = (size_t)(out - buffer);
    return sk_string(text);
}

static sk_expr *sk_expression_list(sk_parser *p, sk_token_kind closing,
                                   unsigned int depth, size_t maximum)
{
    sk_expr *head = NULL;
    sk_expr **tail = &head;
    size_t count = 0;
    while (p->token.kind != closing) {
        if (count++ == maximum)
            sk_fail(p->vm, SNAKELET_SYNTAX_ERROR, p->token.line, "A call can have at most 32 arguments");
        *tail = sk_expression(p, 1, depth);
        tail = &(*tail)->next;
        if (!sk_accept(p, SK_COMMA))
            break;
    }
    sk_expect(p, closing, closing == SK_RPAREN ? "Expected ',' or ')' after an argument" :
              "Expected ',' or ']' after a table element");
    return head;
}

static int sk_binary_precedence(sk_token_kind kind)
{
    switch (kind) {
    case SK_OR: return 1;
    case SK_AND: return 2;
    case SK_EQ: case SK_NE: case SK_LT: case SK_LE: case SK_GT: case SK_GE:
    /* In binary position, 'not' must begin the comparison 'not in'. */
    case SK_IN: case SK_NOT: return 4;
    case SK_PLUS: case SK_MINUS: return 5;
    case SK_STAR: case SK_SLASH: case SK_PERCENT: return 6;
    default: return 0;
    }
}

static sk_expr *sk_primary(sk_parser *p, unsigned int depth)
{
    sk_token token = p->token;
    sk_expr *expr;
    sk_advance(p);
    switch (token.kind) {
    case SK_NONE: return sk_literal(p, sk_none(), token.line);
    case SK_TRUE: return sk_literal(p, sk_numeric(SK_VALUE_BOOL, 1), token.line);
    case SK_FALSE: return sk_literal(p, sk_numeric(SK_VALUE_BOOL, 0), token.line);
    case SK_NUMBER: return sk_literal(p, sk_read_number(p, token), token.line);
    case SK_STRING: return sk_literal(p, sk_read_string(p, token), token.line);
    case SK_NAME:
        expr = sk_new_expr(p, SK_VARIABLE, token.line);
        expr->as.name = token.text;
        return expr;
    case SK_LBRACKET:
        expr = sk_new_expr(p, SK_TABLE, token.line);
        expr->as.items = sk_expression_list(p, SK_RBRACKET, depth + 1, (size_t)-1);
        return expr;
    case SK_LPAREN:
        expr = sk_expression(p, 1, depth + 1);
        sk_expect(p, SK_RPAREN, "Expected ')' after the expression");
        return expr;
    default:
        sk_expected(p, token, "Expected an expression");
        return NULL;
    }
}

static sk_expr *sk_postfix(sk_parser *p, unsigned int depth)
{
    sk_expr *expr = sk_primary(p, depth);
    sk_expr *next;
    sk_token name;
    size_t line;
    for (;;) {
        line = p->token.line;
        if (sk_accept(p, SK_LPAREN)) {
            next = sk_new_expr(p, SK_CALL, line);
            next->as.call.function = expr;
            next->as.call.arguments = sk_expression_list(p, SK_RPAREN, depth + 1, SK_MAX_ARGUMENTS);
        } else if (sk_accept(p, SK_LBRACKET)) {
            next = sk_new_expr(p, SK_INDEX, line);
            next->as.index.object = expr;
            next->as.index.key = sk_expression(p, 1, depth + 1);
            sk_expect(p, SK_RBRACKET, "Expected ']' after the table key");
        } else if (sk_accept(p, SK_DOT)) {
            name = sk_expect(p, SK_NAME, "Expected a field name");
            next = sk_new_expr(p, SK_INDEX, line);
            next->as.index.object = expr;
            next->as.index.key = sk_literal(p, sk_string(name.text), line);
        } else {
            return expr;
        }
        expr = next;
    }
}

static sk_expr *sk_expression(sk_parser *p, int minimum, unsigned int depth)
{
    sk_token token = p->token;
    sk_expr *expr;
    sk_expr *binary;
    int precedence;
    if (depth == SK_MAX_DEPTH)
        sk_fail(p->vm, SNAKELET_SYNTAX_ERROR, token.line, "Expression is nested too deeply");
    if (token.kind == SK_MINUS || (token.kind == SK_NOT && minimum <= 3)) {
        sk_advance(p);
        expr = sk_new_expr(p, SK_UNARY, token.line);
        expr->as.operation.op = token.kind;
        expr->as.operation.left = sk_expression(p, token.kind == SK_NOT ? 3 : 7, depth + 1);
    } else {
        expr = sk_postfix(p, depth);
    }
    while ((precedence = sk_binary_precedence(p->token.kind)) >= minimum) {
        token = p->token;
        sk_advance(p);
        if (token.kind == SK_NOT) {
            sk_expect(p, SK_IN, "Expected 'in' after 'not' in a comparison");
            token.kind = SK_NOT_IN;
        }
        binary = sk_new_expr(p, SK_BINARY, token.line);
        binary->as.operation.op = token.kind;
        binary->as.operation.left = expr;
        binary->as.operation.right = sk_expression(p, precedence + 1, depth + 1);
        expr = binary;
        if (precedence == 4 && sk_binary_precedence(p->token.kind) == 4)
            sk_fail(p->vm, SNAKELET_SYNTAX_ERROR, p->token.line, "Join comparisons with and");
    }
    return expr;
}

static sk_stmt *sk_parse_block(sk_parser *p)
{
    sk_stmt *body;
    sk_expect(p, SK_COLON, "Expected ':' after the block header");
    sk_expect(p, SK_LINE, "Expected a new line after ':'");
    sk_expect(p, SK_INDENT, "Expected an indented block");
    ++p->block_depth;
    body = sk_parse_statements(p);
    --p->block_depth;
    sk_expect(p, SK_DEDENT, "Expected end of block");
    return body;
}

static void sk_parse_definition(sk_parser *p, sk_stmt *stmt)
{
    sk_token name;
    char preview[SK_PREVIEW_SIZE];
    sk_parameter *parameter;
    sk_parameter **tail = &stmt->as.definition.parameters;
    size_t count = 0;
    int saw_default = 0;
    unsigned int handler_depth = p->handler_depth;
    stmt->as.definition.local = p->block_depth != 0;
    stmt->as.definition.name = sk_expect(p, SK_NAME, "Expected a function name").text;
    *tail = NULL;
    sk_expect(p, SK_LPAREN, "Expected '(' after the function name");
    while (p->token.kind != SK_RPAREN) {
        if (count++ == SK_MAX_ARGUMENTS)
            sk_fail(p->vm, SNAKELET_SYNTAX_ERROR, p->token.line, "A function can have at most 32 parameters");
        name = sk_expect(p, SK_NAME, "Expected a parameter name");
        for (parameter = stmt->as.definition.parameters; parameter; parameter = parameter->next) {
            if (sk_text_equal(parameter->name, name.text)) {
                sk_fail_parts(p->vm, SNAKELET_SYNTAX_ERROR, name.line, "Duplicate parameter ",
                              sk_quote(name.text, preview), NULL, NULL, NULL, NULL);
            }
        }
        parameter = (sk_parameter *)sk_parse_alloc(p, sizeof(*parameter), name.line);
        parameter->name = name.text;
        parameter->fallback = NULL;
        parameter->next = NULL;
        if (sk_accept(p, SK_ASSIGN)) {
            parameter->fallback = sk_expression(p, 1, 0);
            saw_default = 1;
        } else if (saw_default) {
            sk_fail_parts(p->vm, SNAKELET_SYNTAX_ERROR, name.line, "Required parameter ",
                          sk_quote(name.text, preview), " follows a parameter with a default",
                          NULL, NULL, NULL);
        }
        *tail = parameter;
        tail = &parameter->next;
        if (!sk_accept(p, SK_COMMA))
            break;
    }
    sk_expect(p, SK_RPAREN, "Expected ',' or ')' after a parameter");
    p->handler_depth = 0;
    stmt->as.definition.body = sk_parse_block(p);
    p->handler_depth = handler_depth;
}

static void sk_parse_for(sk_parser *p, sk_stmt *stmt)
{
    stmt->as.for_loop.collection = NULL;
    stmt->as.for_loop.start = NULL;
    stmt->as.for_loop.local = sk_accept(p, SK_LOCAL);
    stmt->as.for_loop.name = sk_expect(p, SK_NAME, "Expected a loop variable").text;
    sk_expect(p, SK_IN, "Expected 'in' after the loop variable");
    if (p->token.kind == SK_NAME && sk_word(p->token.text, "range")) {
        sk_parser lookahead = *p;
        sk_advance(&lookahead);
        if (lookahead.token.kind == SK_LPAREN) {
            *p = lookahead;
            sk_advance(p);
            stmt->as.for_loop.start = sk_expression(p, 1, 0);
            sk_expect(p, SK_COMMA, "Expected a comma between range bounds");
            stmt->as.for_loop.stop = sk_expression(p, 1, 0);
            stmt->as.for_loop.step = sk_accept(p, SK_COMMA) ? sk_expression(p, 1, 0) : NULL;
            sk_expect(p, SK_RPAREN, "Expected ')' after the range arguments");
        }
    }
    if (!stmt->as.for_loop.start)
        stmt->as.for_loop.collection = sk_expression(p, 1, 0);
    stmt->as.for_loop.body = sk_parse_block(p);
}

static snakelet_status sk_error_kind(sk_parser *p, sk_token token)
{
    char preview[SK_PREVIEW_SIZE];
    static const struct {
        const char *name;
        snakelet_status status;
    } kinds[] = {
        {"SyntaxError", SNAKELET_SYNTAX_ERROR},
        {"KeyError", SNAKELET_KEY_ERROR}, {"TypeError", SNAKELET_TYPE_ERROR},
        {"NameError", SNAKELET_NAME_ERROR}, {"ValueError", SNAKELET_VALUE_ERROR},
        {"ZeroDivisionError", SNAKELET_ZERO_DIVISION_ERROR},
        {"RuntimeError", SNAKELET_RUNTIME_ERROR}
    };
    size_t i;
    for (i = 0; i < sizeof(kinds) / sizeof(kinds[0]); ++i) {
        if (sk_word(token.text, kinds[i].name))
            return kinds[i].status;
    }
    sk_fail_parts(p->vm, SNAKELET_SYNTAX_ERROR, token.line, "Unknown exception kind ",
                  sk_quote(token.text, preview), NULL, NULL, NULL, NULL);
    return SNAKELET_OK;
}

static void sk_parse_attempt(sk_parser *p, sk_stmt *stmt)
{
    sk_handler **tail = &stmt->as.attempt.handlers;
    sk_handler *handler;
    sk_text anonymous = {NULL, 0, NULL};
    int catches_all = 0;
    stmt->as.attempt.body = sk_parse_block(p);
    *tail = NULL;
    while (sk_accept(p, SK_EXCEPT)) {
        if (catches_all)
            sk_fail(p->vm, SNAKELET_SYNTAX_ERROR, p->token.line, "A bare except must come last");
        handler = (sk_handler *)sk_parse_alloc(p, sizeof(*handler), p->token.line);
        handler->name = anonymous;
        handler->next = NULL;
        catches_all = p->token.kind == SK_COLON;
        handler->kind = catches_all ? SNAKELET_OK :
            sk_error_kind(p, sk_expect(p, SK_NAME, "Expected an exception kind"));
        if (!catches_all && sk_accept(p, SK_AS))
            handler->name = sk_expect(p, SK_NAME, "Expected an error variable").text;
        ++p->handler_depth;
        handler->body = sk_parse_block(p);
        --p->handler_depth;
        *tail = handler;
        tail = &handler->next;
    }
    stmt->as.attempt.cleanup = sk_accept(p, SK_FINALLY) ? sk_parse_block(p) : NULL;
    if (!stmt->as.attempt.handlers && !stmt->as.attempt.cleanup) {
        handler = (sk_handler *)sk_parse_alloc(p, sizeof(*handler), stmt->line);
        handler->kind = SNAKELET_OK;
        handler->name = anonymous;
        handler->body = NULL;
        handler->next = NULL;
        stmt->as.attempt.handlers = handler;
    }
}

static sk_stmt *sk_parse_statement(sk_parser *p)
{
    sk_stmt *stmt = (sk_stmt *)sk_parse_alloc(p, sizeof(*stmt), p->token.line);
    sk_expr *expr;
    stmt->line = p->token.line;
    stmt->next = NULL;
    if (p->token.kind == SK_INDENT)
        sk_fail(p->vm, SNAKELET_SYNTAX_ERROR, stmt->line, "Unexpected indentation");
    if (sk_accept(p, SK_IF)) {
        stmt->kind = SK_BRANCH;
        stmt->as.branch.condition = sk_expression(p, 1, 0);
        stmt->as.branch.yes = sk_parse_block(p);
        stmt->as.branch.no = sk_accept(p, SK_ELSE) ? sk_parse_block(p) : NULL;
        return stmt;
    }
    if (sk_accept(p, SK_FOR)) {
        stmt->kind = SK_FOR_LOOP;
        sk_parse_for(p, stmt);
        return stmt;
    }
    if (sk_accept(p, SK_WHILE)) {
        stmt->kind = SK_WHILE_LOOP;
        stmt->as.loop.condition = sk_expression(p, 1, 0);
        stmt->as.loop.body = sk_parse_block(p);
        return stmt;
    }
    if (sk_accept(p, SK_DEF)) {
        stmt->kind = SK_DEFINE;
        sk_parse_definition(p, stmt);
        return stmt;
    }
    if (sk_accept(p, SK_TRY)) {
        stmt->kind = SK_TRY_BLOCK;
        sk_parse_attempt(p, stmt);
        return stmt;
    }
    if (sk_accept(p, SK_LOCAL)) {
        stmt->kind = SK_LET;
        stmt->as.local.name = sk_expect(p, SK_NAME, "Expected a local name").text;
        sk_expect(p, SK_ASSIGN, "Expected '=' after the local name");
        stmt->as.local.value = sk_expression(p, 1, 0);
    } else if (sk_accept(p, SK_RETURN)) {
        stmt->kind = SK_GIVE;
        stmt->as.expression = p->token.kind == SK_LINE ? NULL : sk_expression(p, 1, 0);
    } else if (sk_accept(p, SK_USING)) {
        stmt->kind = SK_IMPORT;
        stmt->as.module = sk_expect(p, SK_NAME, "Expected a module name after using").text;
    } else if (sk_accept(p, SK_NOOP)) {
        stmt->kind = SK_DO_NOTHING;
    } else if (sk_accept(p, SK_RAISE)) {
        stmt->kind = SK_THROW;
        stmt->as.expression = p->token.kind == SK_LINE ? NULL : sk_expression(p, 1, 0);
        if (!stmt->as.expression && p->handler_depth == 0)
            sk_fail(p->vm, SNAKELET_SYNTAX_ERROR, stmt->line, "Bare raise needs an except block");
    } else if (sk_accept(p, SK_DEL)) {
        stmt->kind = SK_DELETE;
        stmt->as.expression = sk_expression(p, 1, 0);
        if (stmt->as.expression->kind != SK_INDEX)
            sk_fail(p->vm, SNAKELET_SYNTAX_ERROR, stmt->line, "Expected a table entry after del");
    } else {
        expr = sk_expression(p, 1, 0);
        if (sk_accept(p, SK_ASSIGN)) {
            if (expr->kind != SK_VARIABLE && expr->kind != SK_INDEX)
                sk_fail(p->vm, SNAKELET_SYNTAX_ERROR, stmt->line, "Expected a name or table entry before =");
            stmt->kind = SK_SET;
            stmt->as.assignment.target = expr;
            stmt->as.assignment.value = sk_expression(p, 1, 0);
        } else {
            if (p->interactive && p->block_depth == 0)
                stmt->kind = SK_SHOW;
            else if (expr->kind == SK_CALL)
                stmt->kind = SK_DO_CALL;
            else
                sk_fail(p->vm, SNAKELET_SYNTAX_ERROR, stmt->line,
                        "An expression used as a statement must be a function call");
            stmt->as.expression = expr;
        }
    }
    sk_expect(p, SK_LINE, "Expected end of line");
    return stmt;
}

static sk_stmt *sk_parse_statements(sk_parser *p)
{
    sk_stmt *head = NULL;
    sk_stmt **tail = &head;
    while (p->token.kind != SK_EOF && p->token.kind != SK_DEDENT) {
        *tail = sk_parse_statement(p);
        tail = &(*tail)->next;
    }
    return head;
}

/* The compiler emits fixed-width instructions. Each function has its own
 * code, and protected blocks use small subroutines with the same locals. */
typedef enum sk_opcode {
    SK_OP_TICK, SK_OP_CONSTANT, SK_OP_LOAD, SK_OP_TABLE, SK_OP_ITEM,
    SK_OP_GET, SK_OP_SET, SK_OP_DELETE, SK_OP_CALL, SK_OP_POP, SK_OP_UNARY,
    SK_OP_BINARY, SK_OP_SHORT_AND, SK_OP_SHORT_OR, SK_OP_JUMP, SK_OP_IF_FALSE,
    SK_OP_SCOPE, SK_OP_LEAVE, SK_OP_LOCAL, SK_OP_STORE, SK_OP_CLOSURE,
    SK_OP_INTEGER, SK_OP_RANGE_STEP, SK_OP_RANGE_NEXT, SK_OP_KEYS, SK_OP_KEY_NEXT,
    SK_OP_TRY, SK_OP_RAISE, SK_OP_RERAISE,
    SK_OP_RETURN, SK_OP_END, SK_OP_SHOW, SK_OP_IMPORT
} sk_opcode;

typedef struct sk_try_code sk_try_code;

typedef struct sk_instruction {
    sk_opcode op;
    size_t line;
    union {
        sk_value constant;
        sk_text name;
        sk_token_kind operation;
        const char *description;
        size_t index;
        struct {
            sk_text name;
            const sk_code *code;
            int local;
        } closure;
        struct {
            sk_text name;
            size_t end;
            int local;
        } iteration;
        const sk_try_code *attempt;
    } as;
} sk_instruction;

struct sk_code {
    sk_instruction *instructions;
    size_t count;
    const sk_text *parameters;
    size_t arity;
    size_t required;
    sk_text name;
};

static void sk_mark_defaults(sk_allocation **gray, const sk_function *function)
{
    size_t i, count = function->code->arity - function->code->required;
    sk_mark_object(gray, function->defaults);
    for (i = 0; i < count; ++i)
        sk_mark_value(gray, function->defaults[i]);
}

typedef struct sk_catch_code {
    snakelet_status kind;
    sk_text name;
    const sk_code *body;
    struct sk_catch_code *next;
} sk_catch_code;

struct sk_try_code {
    const sk_code *body;
    const sk_catch_code *handlers;
    const sk_code *cleanup;
};

typedef struct sk_compiler {
    sk_vm *vm;
    sk_program *program;
    sk_code *code;
    size_t capacity;
} sk_compiler;

static sk_instruction *sk_emit_instruction(sk_compiler *c, sk_opcode op, size_t line)
{
    sk_code *code = c->code;
    sk_instruction *instructions;
    sk_allocation *old;
    sk_instruction *instruction;
    size_t capacity;
    if (code->count == c->capacity) {
        if (c->capacity > (size_t)-1 / sizeof(*instructions) / 2)
            sk_fail(c->vm, SNAKELET_OUT_OF_MEMORY, line, "Bytecode is too large");
        capacity = c->capacity ? c->capacity * 2 : 16;
        old = code->instructions ? (sk_allocation *)code->instructions - 1 : NULL;
        instructions = (sk_instruction *)sk_program_alloc(c->vm, &c->program->storage,
                                                             capacity * sizeof(*instructions), line);
        /* This allocation inserts at the head of storage. Move the older
         * instruction buffer out of that list when replacing it. */
        if (old) {
            sk_allocation **link = &c->program->storage;
            while (*link != old)
                link = &(*link)->header.next;
            *link = old->header.next;
            memcpy(instructions, code->instructions, code->count * sizeof(*instructions));
            sk_free_block(c->vm, old);
        }
        code->instructions = instructions;
        c->capacity = capacity;
    }
    instruction = &code->instructions[code->count++];
    instruction->op = op;
    instruction->line = line;
    return instruction;
}

static size_t sk_emit_index(sk_compiler *c, sk_opcode op, size_t line, size_t index)
{
    size_t position = c->code->count;
    sk_emit_instruction(c, op, line)->as.index = index;
    return position;
}

static void sk_patch_jump(sk_compiler *c, size_t position)
{
    c->code->instructions[position].as.index = c->code->count;
}

static void sk_compile_expression(sk_compiler *c, const sk_expr *expr, unsigned int depth)
{
    const sk_expr *item;
    sk_token_kind operation;
    size_t count = 0;
    size_t jump;
    size_t line = expr->line;
    if (depth >= SK_MAX_DEPTH)
        sk_fail(c->vm, SNAKELET_SYNTAX_ERROR, line, "Expression is nested too deeply");
    switch (expr->kind) {
    case SK_LITERAL:
        sk_emit_instruction(c, SK_OP_CONSTANT, line)->as.constant = expr->as.literal;
        break;
    case SK_VARIABLE:
        sk_emit_instruction(c, SK_OP_LOAD, line)->as.name = expr->as.name;
        break;
    case SK_TABLE:
        sk_emit_instruction(c, SK_OP_TABLE, line);
        for (item = expr->as.items; item; item = item->next) {
            sk_compile_expression(c, item, depth + 1);
            sk_emit_instruction(c, SK_OP_ITEM, item->line);
        }
        break;
    case SK_INDEX:
        sk_compile_expression(c, expr->as.index.object, depth + 1);
        sk_compile_expression(c, expr->as.index.key, depth + 1);
        sk_emit_instruction(c, SK_OP_GET, line);
        break;
    case SK_CALL:
        sk_compile_expression(c, expr->as.call.function, depth + 1);
        for (item = expr->as.call.arguments; item; item = item->next) {
            sk_compile_expression(c, item, depth + 1);
            ++count;
        }
        sk_emit_index(c, SK_OP_CALL, line, count);
        break;
    case SK_UNARY:
        sk_compile_expression(c, expr->as.operation.left, depth + 1);
        sk_emit_instruction(c, SK_OP_UNARY, line)->as.operation = expr->as.operation.op;
        break;
    case SK_BINARY:
        operation = expr->as.operation.op;
        sk_compile_expression(c, expr->as.operation.left, depth + 1);
        if (operation == SK_AND || operation == SK_OR) {
            jump = sk_emit_index(c, operation == SK_AND ? SK_OP_SHORT_AND : SK_OP_SHORT_OR,
                                 line, 0);
            sk_compile_expression(c, expr->as.operation.right, depth + 1);
            sk_patch_jump(c, jump);
        } else {
            sk_compile_expression(c, expr->as.operation.right, depth + 1);
            sk_emit_instruction(c, SK_OP_BINARY, line)->as.operation = operation;
        }
        break;
    }
}

static sk_code *sk_compile_code(sk_vm *vm, sk_program *program, const sk_stmt *statements,
                               const sk_parameter *parameters);
static void sk_compile_statements(sk_compiler *c, const sk_stmt *stmt);

static void sk_compile_scope(sk_compiler *c, const sk_stmt *stmt, size_t line)
{
    if (stmt) {
        sk_emit_instruction(c, SK_OP_SCOPE, line);
        sk_compile_statements(c, stmt);
        sk_emit_instruction(c, SK_OP_LEAVE, line);
    }
}

static const sk_try_code *sk_compile_attempt(sk_compiler *c, const sk_stmt *stmt)
{
    sk_try_code *attempt;
    sk_catch_code *handler, *previous = NULL;
    const sk_handler *source;
    attempt = (sk_try_code *)sk_program_alloc(c->vm, &c->program->storage,
                                              sizeof(*attempt), stmt->line);
    attempt->body = sk_compile_code(c->vm, c->program, stmt->as.attempt.body, NULL);
    attempt->handlers = NULL;
    for (source = stmt->as.attempt.handlers; source; source = source->next) {
        handler = (sk_catch_code *)sk_program_alloc(c->vm, &c->program->storage,
                                                    sizeof(*handler), stmt->line);
        handler->kind = source->kind;
        handler->name = source->name;
        handler->body = sk_compile_code(c->vm, c->program, source->body, NULL);
        handler->next = NULL;
        if (previous)
            previous->next = handler;
        else
            attempt->handlers = handler;
        previous = handler;
    }
    attempt->cleanup = stmt->as.attempt.cleanup ?
        sk_compile_code(c->vm, c->program, stmt->as.attempt.cleanup, NULL) : NULL;
    return attempt;
}

static void sk_compile_statements(sk_compiler *c, const sk_stmt *stmt)
{
    const sk_expr *target;
    const sk_parameter *parameter;
    sk_code *body;
    const sk_try_code *attempt;
    sk_instruction *instruction;
    size_t line, start, skip, done;
    for (; stmt; stmt = stmt->next) {
        line = stmt->line;
        sk_emit_instruction(c, SK_OP_TICK, line);
        switch (stmt->kind) {
        case SK_DO_NOTHING:
            break;
        case SK_LET:
            sk_compile_expression(c, stmt->as.local.value, 0);
            sk_emit_instruction(c, SK_OP_LOCAL, line)->as.name = stmt->as.local.name;
            break;
        case SK_SET:
            sk_compile_expression(c, stmt->as.assignment.value, 0);
            target = stmt->as.assignment.target;
            if (target->kind == SK_VARIABLE) {
                sk_emit_instruction(c, SK_OP_STORE, line)->as.name = target->as.name;
                break;
            }
            sk_compile_expression(c, target->as.index.object, 0);
            sk_compile_expression(c, target->as.index.key, 0);
            sk_emit_instruction(c, SK_OP_SET, line);
            break;
        case SK_DELETE:
            target = stmt->as.expression;
            sk_compile_expression(c, target->as.index.object, 0);
            sk_compile_expression(c, target->as.index.key, 0);
            sk_emit_instruction(c, SK_OP_DELETE, line);
            break;
        case SK_DO_CALL: case SK_SHOW:
            sk_compile_expression(c, stmt->as.expression, 0);
            sk_emit_instruction(c, stmt->kind == SK_SHOW ? SK_OP_SHOW : SK_OP_POP, line);
            break;
        case SK_BRANCH:
            sk_compile_expression(c, stmt->as.branch.condition, 0);
            skip = sk_emit_index(c, SK_OP_IF_FALSE, line, 0);
            sk_compile_scope(c, stmt->as.branch.yes, line);
            if (stmt->as.branch.no) {
                done = sk_emit_index(c, SK_OP_JUMP, line, 0);
                sk_patch_jump(c, skip);
                sk_compile_scope(c, stmt->as.branch.no, line);
                sk_patch_jump(c, done);
            } else {
                sk_patch_jump(c, skip);
            }
            break;
        case SK_WHILE_LOOP:
            start = c->code->count - 1;
            sk_compile_expression(c, stmt->as.loop.condition, 0);
            skip = sk_emit_index(c, SK_OP_IF_FALSE, line, 0);
            sk_compile_scope(c, stmt->as.loop.body, line);
            sk_emit_index(c, SK_OP_JUMP, line, start);
            sk_patch_jump(c, skip);
            break;
        case SK_FOR_LOOP:
            if (stmt->as.for_loop.collection) {
                sk_compile_expression(c, stmt->as.for_loop.collection, 0);
                sk_emit_instruction(c, SK_OP_KEYS, line);
            } else {
                sk_compile_expression(c, stmt->as.for_loop.start, 0);
                sk_emit_instruction(c, SK_OP_INTEGER, line)->as.description = "range start";
                sk_compile_expression(c, stmt->as.for_loop.stop, 0);
                sk_emit_instruction(c, SK_OP_INTEGER, line)->as.description = "range stop";
                if (stmt->as.for_loop.step) {
                    sk_compile_expression(c, stmt->as.for_loop.step, 0);
                    sk_emit_instruction(c, SK_OP_RANGE_STEP, line);
                } else {
                    instruction = sk_emit_instruction(c, SK_OP_CONSTANT, line);
                    instruction->as.constant = sk_numeric(SK_VALUE_NUMBER, 1);
                }
            }
            start = c->code->count;
            instruction = sk_emit_instruction(c, stmt->as.for_loop.collection
                                               ? SK_OP_KEY_NEXT : SK_OP_RANGE_NEXT, line);
            instruction->as.iteration.name = stmt->as.for_loop.name;
            instruction->as.iteration.local = stmt->as.for_loop.local;
            sk_compile_statements(c, stmt->as.for_loop.body);
            sk_emit_instruction(c, SK_OP_LEAVE, line);
            sk_emit_index(c, SK_OP_JUMP, line, start);
            c->code->instructions[start].as.iteration.end = c->code->count;
            break;
        case SK_DEFINE:
            body = sk_compile_code(c->vm, c->program, stmt->as.definition.body,
                                   stmt->as.definition.parameters);
            body->name = stmt->as.definition.name;
            for (parameter = stmt->as.definition.parameters; parameter; parameter = parameter->next) {
                if (parameter->fallback)
                    sk_compile_expression(c, parameter->fallback, 0);
            }
            instruction = sk_emit_instruction(c, SK_OP_CLOSURE, line);
            instruction->as.closure.name = stmt->as.definition.name;
            instruction->as.closure.code = body;
            instruction->as.closure.local = stmt->as.definition.local;
            break;
        case SK_GIVE:
            if (stmt->as.expression)
                sk_compile_expression(c, stmt->as.expression, 0);
            else
                sk_emit_instruction(c, SK_OP_CONSTANT, line)->as.constant = sk_none();
            sk_emit_instruction(c, SK_OP_RETURN, line);
            break;
        case SK_IMPORT:
            sk_emit_instruction(c, SK_OP_IMPORT, line)->as.name = stmt->as.module;
            break;
        case SK_TRY_BLOCK:
            attempt = sk_compile_attempt(c, stmt);
            sk_emit_instruction(c, SK_OP_TRY, line)->as.attempt = attempt;
            break;
        case SK_THROW:
            if (stmt->as.expression) {
                sk_compile_expression(c, stmt->as.expression, 0);
                sk_emit_instruction(c, SK_OP_RAISE, line);
            } else {
                sk_emit_instruction(c, SK_OP_RERAISE, line);
            }
            break;
        }
    }
}

static sk_code *sk_compile_code(sk_vm *vm, sk_program *program, const sk_stmt *statements,
                               const sk_parameter *parameters)
{
    sk_compiler compiler;
    sk_code *code;
    const sk_parameter *parameter;
    sk_text *names;
    size_t line = statements ? statements->line : 0;
    code = (sk_code *)sk_program_alloc(vm, &program->storage, sizeof(*code), line);
    code->instructions = NULL;
    code->count = code->arity = code->required = 0;
    code->parameters = NULL;
    code->name = sk_static_text("");
    for (parameter = parameters; parameter; parameter = parameter->next) {
        ++code->arity;
        if (!parameter->fallback)
            ++code->required;
    }
    if (code->arity) {
        names = (sk_text *)sk_program_alloc(vm, &program->storage,
                                            code->arity * sizeof(*names), line);
        code->parameters = names;
        for (parameter = parameters; parameter; parameter = parameter->next)
            *names++ = parameter->name;
    }
    compiler.vm = vm;
    compiler.program = program;
    compiler.code = code;
    compiler.capacity = 0;
    sk_compile_statements(&compiler, statements);
    sk_emit_instruction(&compiler, SK_OP_END, line);
    return code;
}

static int sk_value_equal(sk_value a, sk_value b)
{
    if (a.type != b.type)
        return 0;
    switch (a.type) {
    case SK_VALUE_NUMBER: case SK_VALUE_BOOL: return a.as.number == b.as.number;
    case SK_VALUE_STRING: return sk_text_equal(a.as.string, b.as.string);
    case SK_VALUE_TABLE: return a.as.table == b.as.table;
    case SK_VALUE_FUNCTION: return a.as.function == b.as.function;
    case SK_VALUE_HANDLE: return a.as.handle == b.as.handle;
    case SK_VALUE_NATIVE: return a.as.native.call == b.as.native.call &&
        a.as.native.context == b.as.native.context;
    default: return 1;
    }
}

static sk_entry *sk_find(sk_table *table, sk_value key)
{
    size_t i;
    for (i = table->count; i != 0; --i) {
        if (sk_value_equal(table->entries[i - 1].key, key))
            return &table->entries[i - 1];
    }
    return NULL;
}

static void sk_append(sk_vm *vm, sk_table *table, sk_value key,
                      sk_value value, size_t line)
{
    size_t capacity;
    sk_entry *entries;
    if (table->count == table->capacity) {
        if (table->capacity > (size_t)-1 / sizeof(*entries) / 2)
            sk_fail(vm, SNAKELET_OUT_OF_MEMORY, line, "Out of memory");
        capacity = table->capacity ? table->capacity * 2 : 8;
        entries = (sk_entry *)sk_allocate(vm, capacity * sizeof(*entries), line, SK_HEAP_BYTES);
        if (table->count)
            memcpy(entries, table->entries, table->count * sizeof(*entries));
        table->entries = entries;
        table->capacity = capacity;
    }
    table->entries[table->count].key = key;
    table->entries[table->count++].value = value;
}

static void sk_store(sk_vm *vm, sk_table *table, sk_value key,
                     sk_value value, size_t line)
{
    sk_entry *entry = sk_find(table, key);
    if (entry)
        entry->value = value;
    else
        sk_append(vm, table, key, value, line);
}

static sk_binding *sk_find_local(sk_binding *locals, sk_text name)
{
    for (; locals; locals = locals->outer) {
        if (sk_text_equal(locals->name, name))
            return locals;
    }
    return NULL;
}

static sk_binding *sk_declare(sk_vm *vm, sk_binding *locals, sk_text name,
                              sk_value value, size_t line)
{
    sk_binding *binding = (sk_binding *)sk_allocate(vm, sizeof(*binding), line, SK_HEAP_BINDING);
    binding->outer = locals;
    binding->name = name;
    binding->value = value;
    return binding;
}

static sk_table *sk_script_globals(sk_vm *vm)
{
    return vm->program && vm->program->globals ? vm->program->globals : &vm->globals;
}

static void sk_set_named(sk_vm *vm, sk_table *table, sk_text name, sk_value value, size_t line)
{
    sk_entry *entry = sk_find(table, sk_string(name));
    if (entry) {
        entry->value = value;
    } else {
        name = sk_copy_text(vm, name.bytes, name.length);
        sk_append(vm, table, sk_string(name), value, line);
    }
}

static void sk_set_global(sk_vm *vm, sk_text name, sk_value value, size_t line)
{
    sk_set_named(vm, sk_script_globals(vm), name, value, line);
}

static void sk_assign_name(sk_vm *vm, sk_binding *locals, sk_text name,
                            sk_value value, size_t line)
{
    sk_binding *binding = sk_find_local(locals, name);
    if (binding)
        binding->value = value;
    else
        sk_set_global(vm, name, value, line);
}

static const char *sk_type_name(sk_value value);

static void sk_wrong_type(sk_vm *vm, size_t line, const char *expected, sk_value value)
{
    sk_fail_parts(vm, SNAKELET_TYPE_ERROR, line, expected, ", got ",
                  sk_type_name(value), NULL, NULL, NULL);
}

static double sk_number(sk_vm *vm, sk_value value, size_t line, const char *expected)
{
    if (value.type != SK_VALUE_NUMBER)
        sk_wrong_type(vm, line, expected, value);
    return value.as.number;
}

static void sk_invalid_integer(sk_vm *vm, sk_value value, size_t line, const char *role);

static double sk_integer(sk_vm *vm, sk_value value, size_t line, const char *role)
{
    double number;
    if (value.type != SK_VALUE_NUMBER)
        sk_fail_parts(vm, SNAKELET_TYPE_ERROR, line, role, " must be a whole number, got ",
                      sk_type_name(value), NULL, NULL, NULL);
    number = value.as.number;
    if (!(number >= -SK_MAX_INTEGER && number <= SK_MAX_INTEGER) || floor(number) != number)
        sk_invalid_integer(vm, value, line, role);
    return number;
}

static size_t sk_utf8_width(const unsigned char *bytes, size_t remaining)
{
    unsigned int first = bytes[0];
    size_t width, i;
    if (first >= 0xc2 && first <= 0xdf)
        width = 2;
    else if (first >= 0xe0 && first <= 0xef)
        width = 3;
    else if (first >= 0xf0 && first <= 0xf4)
        width = 4;
    else
        return 1;
    if (remaining < width)
        return 1;
    /* Exclude overlong encodings, surrogates, and values above U+10FFFF. */
    if ((first == 0xe0 && bytes[1] < 0xa0) || (first == 0xed && bytes[1] > 0x9f) ||
        (first == 0xf0 && bytes[1] < 0x90) || (first == 0xf4 && bytes[1] > 0x8f))
        return 1;
    for (i = 1; i < width; ++i) {
        if (bytes[i] < 0x80 || bytes[i] > 0xbf)
            return 1;
    }
    return width;
}

static size_t sk_text_length(sk_text text)
{
    const unsigned char *bytes = (const unsigned char *)text.bytes;
    size_t i = 0, length = 0;
    while (i < text.length) {
        i += sk_utf8_width(bytes + i, text.length - i);
        ++length;
    }
    return length;
}

static size_t sk_text_advance(sk_text text, size_t offset, double count)
{
    const unsigned char *bytes = (const unsigned char *)text.bytes;
    while (offset < text.length && count > 0) {
        offset += sk_utf8_width(bytes + offset, text.length - offset);
        --count;
    }
    return offset;
}

static sk_text sk_require_string(sk_vm *vm, sk_value value, size_t line, const char *expected)
{
    if (value.type != SK_VALUE_STRING)
        sk_wrong_type(vm, line, expected, value);
    return value.as.string;
}

/* Unicode White_Space contains only code points in the first three UTF-8 widths. */
static int sk_text_space(const unsigned char *bytes, size_t width)
{
    unsigned long codepoint = bytes[0];
    if (width == 1)
        return codepoint == 0x20 || (codepoint >= 0x09 && codepoint <= 0x0d);
    if (width == 2)
        codepoint = ((codepoint & 0x1f) << 6) | (bytes[1] & 0x3f);
    else if (width == 3)
        codepoint = ((codepoint & 0x0f) << 12) | ((bytes[1] & 0x3fUL) << 6) | (bytes[2] & 0x3f);
    else
        return 0;
    return codepoint == 0x85 || codepoint == 0xa0 || codepoint == 0x1680 ||
        (codepoint >= 0x2000 && codepoint <= 0x200a) || codepoint == 0x2028 ||
        codepoint == 0x2029 || codepoint == 0x202f || codepoint == 0x205f || codepoint == 0x3000;
}

static sk_value sk_trim_text(sk_vm *vm, const sk_value *arguments, size_t count, size_t line)
{
    sk_text text;
    const unsigned char *bytes;
    size_t first = 0, last = 0, offset, width;
    sk_check_arity(vm, line, sk_static_text("trim"), 1, 1, count);
    text = sk_require_string(vm, arguments[0], line, "trim text must be a string");
    bytes = (const unsigned char *)text.bytes;
    while (first < text.length) {
        width = sk_utf8_width(bytes + first, text.length - first);
        if (!sk_text_space(bytes + first, width))
            break;
        first += width;
    }
    if (first == text.length)
        return sk_string(sk_static_text(""));
    for (offset = first; offset < text.length; offset += width) {
        width = sk_utf8_width(bytes + offset, text.length - offset);
        if (!sk_text_space(bytes + offset, width))
            last = offset + width;
    }
    if (first == 0 && last == text.length)
        return arguments[0];
    return sk_string(sk_copy_text(vm, text.bytes + first, last - first));
}

/* Search at code point boundaries, including the position after the end. */
static size_t sk_text_find(sk_text text, sk_text needle, size_t offset)
{
    const unsigned char *bytes = (const unsigned char *)text.bytes;
    size_t end, check;
    while (needle.length <= text.length - offset) {
        if (memcmp(bytes + offset, needle.bytes, needle.length) == 0) {
            end = offset + needle.length;
            if (end == text.length || (bytes[end] & 0xc0) != 0x80)
                return offset;
            /* A host string can contain malformed UTF-8. Check whether a
             * match ending before a continuation byte crosses a boundary. */
            check = offset;
            while (check < end)
                check += sk_utf8_width(bytes + check, text.length - check);
            if (check == end)
                return offset;
        }
        if (offset == text.length)
            break;
        offset += sk_utf8_width(bytes + offset, text.length - offset);
    }
    return (size_t)-1;
}

static sk_value sk_find_text(sk_vm *vm, const sk_value *arguments, size_t count, size_t line)
{
    sk_text text, needle;
    double start = 0;
    size_t index = 0, offset = 0, match;
    sk_check_arity(vm, line, sk_static_text("find"), 2, 3, count);
    text = sk_require_string(vm, arguments[0], line, "find text must be a string");
    needle = sk_require_string(vm, arguments[1], line, "find needle must be a string");
    if (count == 3)
        start = sk_integer(vm, arguments[2], line, "find start");
    if (start < 0)
        sk_fail(vm, SNAKELET_VALUE_ERROR, line, "find expects a non-negative start");
    while (offset < text.length && (double)index < start) {
        offset = sk_text_advance(text, offset, 1);
        ++index;
    }
    if ((double)index < start)
        return sk_none();
    match = sk_text_find(text, needle, offset);
    if (match == (size_t)-1)
        return sk_none();
    while (offset < match) {
        offset = sk_text_advance(text, offset, 1);
        ++index;
    }
    return sk_numeric(SK_VALUE_NUMBER, (double)index);
}

static sk_value sk_substr(sk_vm *vm, const sk_value *arguments, size_t count, size_t line)
{
    sk_text text;
    double start, length = 0;
    size_t first, end;
    sk_check_arity(vm, line, sk_static_text("substr"), 2, 3, count);
    text = sk_require_string(vm, arguments[0], line, "substr text must be a string");
    start = sk_integer(vm, arguments[1], line, "substr start");
    if (count == 3)
        length = sk_integer(vm, arguments[2], line, "substr length");
    if (start < 0 || length < 0)
        sk_fail(vm, SNAKELET_VALUE_ERROR, line, "substr expects non-negative bounds");
    first = sk_text_advance(text, 0, start);
    end = count == 3 ? sk_text_advance(text, first, length) : text.length;
    if (first == 0 && end == text.length)
        return arguments[0];
    if (first == end)
        return sk_string(sk_static_text(""));
    return sk_string(sk_copy_text(vm, text.bytes + first, end - first));
}

static sk_table *sk_require_table(sk_vm *vm, sk_value value, size_t line, const char *expected)
{
    if (value.type != SK_VALUE_TABLE)
        sk_wrong_type(vm, line, expected, value);
    return value.as.table;
}

static void sk_check_key(sk_vm *vm, sk_value key, size_t line)
{
    if (key.type != SK_VALUE_STRING && key.type != SK_VALUE_NUMBER)
        sk_wrong_type(vm, line, "Table keys must be strings or whole numbers", key);
    if (key.type != SK_VALUE_STRING)
        sk_integer(vm, key, line, "Table key");
}

static int sk_truth(sk_value value)
{
    return value.type != SK_VALUE_NONE && (value.type != SK_VALUE_BOOL || value.as.number != 0);
}

static void sk_write(sk_vm *vm, const char *bytes, size_t length, size_t line)
{
    if (!vm->write || vm->write(vm->context, bytes, length) != 0)
        sk_fail(vm, SNAKELET_RUNTIME_ERROR, line, "The host could not write output");
}

/* Enough room for the significand and any exponent representable as int. */
#define SK_NUMBER_TEXT_SIZE (24 + sizeof(int) * CHAR_BIT)

static sk_text sk_format_value(sk_vm *vm, sk_value value, char *number,
                               int invariant, size_t line)
{
    const char *decimal;
    char *buffer, *point;
    size_t decimal_length;
    switch (value.type) {
    case SK_VALUE_NONE: return sk_static_text("None");
    case SK_VALUE_BOOL: return sk_static_text(value.as.number ? "True" : "False");
    case SK_VALUE_NUMBER:
        if (invariant && value.as.number == 0)
            return sk_static_text("0");
        decimal = localeconv()->decimal_point;
        decimal_length = strlen(decimal);
        if (decimal_length > (size_t)-1 - SK_NUMBER_TEXT_SIZE)
            sk_fail(vm, SNAKELET_OUT_OF_MEMORY, line, "Out of memory");
        buffer = decimal_length <= 1 ? number :
            (char *)sk_allocate(vm, SK_NUMBER_TEXT_SIZE + decimal_length, line, SK_HEAP_BYTES);
        /* C89 has no snprintf. This format has a bounded output length. */
#if defined(__APPLE__) && defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif
        sprintf(buffer, "%.17g", value.as.number);
#if defined(__APPLE__) && defined(__clang__)
#pragma clang diagnostic pop
#endif
        if (invariant && strcmp(decimal, ".") != 0) {
            point = strstr(buffer, decimal);
            if (point) {
                *point = '.';
                memmove(point + 1, point + decimal_length, strlen(point + decimal_length) + 1);
            }
        }
        return sk_static_text(buffer);
    case SK_VALUE_STRING: return value.as.string;
    case SK_VALUE_TABLE: return sk_static_text("<table>");
    case SK_VALUE_HANDLE: return sk_static_text("<handle>");
    default: return sk_static_text("<function>");
    }
}

static void sk_print_value(sk_vm *vm, sk_value value, size_t line)
{
    char number[SK_NUMBER_TEXT_SIZE];
    sk_text text = sk_format_value(vm, value, number, 0, line);
    sk_write(vm, text.bytes, text.length, line);
}

static sk_value sk_to_string(sk_vm *vm, sk_value value, size_t line)
{
    char number[SK_NUMBER_TEXT_SIZE];
    sk_text text;
    if (value.type == SK_VALUE_STRING)
        return value;
    text = sk_format_value(vm, value, number, 1, line);
    return sk_string(sk_copy_text(vm, text.bytes, text.length));
}

static void sk_invalid_integer(sk_vm *vm, sk_value value, size_t line, const char *role)
{
    char number[SK_NUMBER_TEXT_SIZE];
    sk_text text = sk_format_value(vm, value, number, 1, line);
    const char *expected = value.as.number < -SK_MAX_INTEGER || value.as.number > SK_MAX_INTEGER
        ? " must be between -9007199254740991 and 9007199254740991, got "
        : " must be a whole number, got ";
    sk_fail_parts(vm, SNAKELET_VALUE_ERROR, line, role, expected, text.bytes, NULL, NULL, NULL);
}

static int sk_number_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

static void sk_bad_number_text(sk_vm *vm, sk_text text, size_t line)
{
    char preview[SK_PREVIEW_SIZE];
    sk_fail_parts(vm, SNAKELET_VALUE_ERROR, line, "number cannot convert ",
                  sk_quote(text, preview), " to a finite number", NULL, NULL, NULL);
}

static double sk_parse_number(sk_vm *vm, sk_text text, size_t line)
{
    const char *start = text.bytes, *end = start + text.length;
    const char *cursor, *digits, *point = NULL, *decimal;
    size_t length, prefix, decimal_length;
    char local[64], *buffer, *parsed;
    double number;
    while (start < end && sk_number_space(*start))
        ++start;
    while (end > start && sk_number_space(end[-1]))
        --end;
    cursor = start;
    if (cursor < end && (*cursor == '+' || *cursor == '-'))
        ++cursor;
    digits = cursor;
    while (cursor < end && sk_digit(*cursor))
        ++cursor;
    if (cursor < end && *cursor == '.') {
        point = cursor++;
        while (cursor < end && sk_digit(*cursor))
            ++cursor;
    }
    if (cursor == digits || (point == digits && cursor == point + 1))
        sk_bad_number_text(vm, text, line);
    if (cursor < end && (*cursor == 'e' || *cursor == 'E')) {
        ++cursor;
        if (cursor < end && (*cursor == '+' || *cursor == '-'))
            ++cursor;
        digits = cursor;
        while (cursor < end && sk_digit(*cursor))
            ++cursor;
        if (cursor == digits)
            sk_bad_number_text(vm, text, line);
    }
    if (cursor != end)
        sk_bad_number_text(vm, text, line);

    /* Keep the script syntax independent of the host's decimal separator. */
    decimal = point ? localeconv()->decimal_point : "";
    decimal_length = strlen(decimal);
    length = (size_t)(end - start);
    if (length > (size_t)-1 - 1 - decimal_length)
        sk_fail(vm, SNAKELET_OUT_OF_MEMORY, line, "Out of memory");
    buffer = length + decimal_length < sizeof(local) ? local :
        (char *)sk_allocate(vm, length + decimal_length + 1, line, SK_HEAP_BYTES);
    if (point) {
        prefix = (size_t)(point - start);
        memcpy(buffer, start, prefix);
        memcpy(buffer + prefix, decimal, decimal_length);
        memcpy(buffer + prefix + decimal_length, point + 1, length - prefix - 1);
        length = length - 1 + decimal_length;
    } else {
        memcpy(buffer, start, length);
    }
    buffer[length] = '\0';
    errno = 0;
    number = strtod(buffer, &parsed);
    if (parsed != buffer + length || !(number >= -DBL_MAX && number <= DBL_MAX) ||
        (errno == ERANGE && fabs(number) >= DBL_MAX))
        sk_bad_number_text(vm, text, line);
    return number;
}

static const char *sk_type_name(sk_value value)
{
    switch (value.type) {
    case SK_VALUE_NONE: return "none";
    case SK_VALUE_BOOL: return "boolean";
    case SK_VALUE_NUMBER: return "number";
    case SK_VALUE_STRING: return "string";
    case SK_VALUE_TABLE: return "table";
    case SK_VALUE_HANDLE: return "handle";
    default: return "function";
    }
}

static int sk_execute(sk_vm *vm, sk_binding *locals, const sk_code *code,
                      sk_value *result, sk_binding **session);

static void sk_push(sk_vm *vm, sk_value value, size_t line)
{
    size_t capacity;
    sk_value *stack;
    if (vm->stack_count == vm->stack_capacity) {
        if (vm->stack_capacity > (size_t)-1 / sizeof(*stack) / 2)
            sk_fail(vm, SNAKELET_OUT_OF_MEMORY, line, "Out of memory");
        capacity = vm->stack_capacity ? vm->stack_capacity * 2 : 16;
        stack = (sk_value *)vm->allocate(vm->alloc_context, vm->stack,
                                        vm->stack_capacity * sizeof(*stack),
                                        capacity * sizeof(*stack));
        if (!stack) {
            sk_fail(vm, SNAKELET_OUT_OF_MEMORY, line, "Out of memory");
            return;
        }
        vm->stack = stack;
        vm->stack_capacity = capacity;
    }
    vm->stack[vm->stack_count++] = value;
}

static sk_value sk_call_native(sk_vm *vm, sk_value function, const sk_value *arguments,
                              size_t count, size_t line)
{
    size_t base = vm->stack_base;
    size_t top = vm->stack_count;
    size_t i;
    snakelet_status status;
    sk_fault fault;
    sk_value result = sk_none();
    for (i = 0; i < count; ++i)
        sk_push(vm, arguments[i], line);
    vm->stack_base = top;
    status = function.as.native.call(vm, function.as.native.context);
    if (vm->stack_count > top + count)
        result = vm->stack[vm->stack_count - 1];
    vm->stack_count = top;
    vm->stack_base = base;
    if (status != SNAKELET_OK) {
        if (status < SNAKELET_NAME_ERROR || status > SNAKELET_OUT_OF_MEMORY)
            status = SNAKELET_RUNTIME_ERROR;
        if (status == SNAKELET_OUT_OF_MEMORY)
            sk_fail(vm, status, line, "Out of memory");
        if (result.type != SK_VALUE_STRING)
            sk_fail(vm, status, line, "Native function failed");
        fault.status = status;
        fault.line = line;
        fault.message = result.as.string;
        fault.program = vm->program;
        sk_throw(vm, fault);
    }
    return result;
}

/* Keep the jump target in a separate frame. The caller owns the result and
 * saved fault, so neither becomes indeterminate after a longjmp. */
static int sk_protect(sk_vm *vm, sk_binding *locals, const sk_code *body,
                      sk_value *result)
{
    jmp_buf target;
    jmp_buf *previous = vm->script_handler;
    const sk_fault *caught = vm->caught_fault;
    unsigned int depth = vm->call_depth;
    size_t stack_count = vm->stack_count;
    size_t stack_base = vm->stack_base;
    sk_roots *roots = vm->roots;
    sk_program *program = vm->program;
    int returned;
    vm->script_handler = &target;
    if (setjmp(target) == 0)
        returned = sk_execute(vm, locals, body, result, NULL);
    else
        returned = -1;
    vm->script_handler = previous;
    vm->caught_fault = caught;
    vm->call_depth = depth;
    vm->stack_count = stack_count;
    vm->stack_base = stack_base;
    vm->roots = roots;
    vm->program = program;
    return returned;
}

static int sk_execute_attempt(sk_vm *vm, sk_binding *locals,
                              const sk_try_code *attempt, size_t line, sk_value *result)
{
    const sk_catch_code *handler;
    const sk_fault *outer = vm->caught_fault;
    sk_fault pending;
    sk_binding *handler_locals;
    sk_roots roots, error_root;
    int cleanup;
    int outcome;
    sk_push_roots(vm, &roots);
    roots.fault = outer;
    outcome = sk_protect(vm, locals, attempt->body, result);
    if (outcome < 0) {
        pending = vm->fault;
        for (handler = attempt->handlers; handler; handler = handler->next) {
            if (handler->kind != SNAKELET_OK && handler->kind != pending.status)
                continue;
            handler_locals = locals;
            if (handler->name.bytes)
                handler_locals = sk_declare(vm, locals, handler->name,
                                           sk_string(pending.message), line);
            vm->caught_fault = &pending;
            outcome = sk_protect(vm, handler_locals, handler->body, result);
            vm->caught_fault = outer;
            if (outcome < 0)
                pending = vm->fault;
            break;
        }
    }
    if (attempt->cleanup) {
        sk_push_roots(vm, &error_root);
        if (outcome < 0)
            error_root.fault = &pending;
        cleanup = sk_protect(vm, locals, attempt->cleanup, result);
        vm->roots = error_root.previous;
        if (cleanup < 0)
            sk_throw(vm, vm->fault);
        if (cleanup > 0) {
            vm->roots = roots.previous;
            return cleanup;
        }
    }
    if (outcome < 0)
        sk_throw(vm, pending);
    vm->roots = roots.previous;
    return outcome;
}

static sk_table *sk_new_table(sk_vm *vm, size_t line);

static sk_value sk_key_snapshot(sk_vm *vm, sk_value value, size_t line, const char *expected)
{
    sk_table *table = sk_require_table(vm, value, line, expected);
    sk_value result;
    size_t i;
    result.type = SK_VALUE_TABLE;
    result.as.table = sk_new_table(vm, line);
    for (i = 0; i < table->count; ++i)
        sk_append(vm, result.as.table, sk_numeric(SK_VALUE_NUMBER, (double)i),
                  table->entries[i].key, line);
    return result;
}

static size_t sk_text_add_size(sk_vm *vm, size_t length, size_t extra, size_t line)
{
    if (length > (size_t)-1 - extra)
        sk_fail(vm, SNAKELET_OUT_OF_MEMORY, line, "Out of memory");
    return length + extra;
}

static sk_value sk_split_text(sk_vm *vm, const sk_value *arguments, size_t count, size_t line)
{
    sk_value result;
    sk_text text, separator, part;
    sk_table *table;
    size_t offset = 0, match;
    double limit = -1;
    sk_check_arity(vm, line, sk_static_text("split"), 2, 3, count);
    text = sk_require_string(vm, arguments[0], line, "split text must be a string");
    separator = sk_require_string(vm, arguments[1], line, "split separator must be a string");
    if (separator.length == 0)
        sk_fail(vm, SNAKELET_VALUE_ERROR, line, "split separator cannot be empty");
    if (count == 3)
        limit = sk_integer(vm, arguments[2], line, "split maxsplit");
    if (limit < -1)
        sk_fail(vm, SNAKELET_VALUE_ERROR, line, "maxsplit must be -1 or non-negative");
    table = sk_new_table(vm, line);
    while (limit != 0) {
        match = sk_text_find(text, separator, offset);
        if (match == (size_t)-1)
            break;
        part = sk_copy_text(vm, text.bytes + offset, match - offset);
        sk_append(vm, table, sk_numeric(SK_VALUE_NUMBER, (double)table->count), sk_string(part), line);
        offset = match + separator.length;
        if (limit > 0)
            --limit;
    }
    part = offset == 0 ? text : sk_copy_text(vm, text.bytes + offset, text.length - offset);
    sk_append(vm, table, sk_numeric(SK_VALUE_NUMBER, (double)table->count), sk_string(part), line);
    result.type = SK_VALUE_TABLE;
    result.as.table = table;
    return result;
}

static sk_value sk_join_text(sk_vm *vm, const sk_value *arguments, size_t count, size_t line)
{
    sk_table *table;
    sk_entry *entry;
    sk_text separator, text, *parts;
    size_t i, length = 0;
    char *output;
    sk_check_arity(vm, line, sk_static_text("join"), 2, 2, count);
    table = sk_require_table(vm, arguments[0], line, "join items must be a table");
    separator = sk_require_string(vm, arguments[1], line, "join separator must be a string");
    if (table->count == 0)
        return sk_string(sk_static_text(""));
    if (table->count > (size_t)-1 / sizeof(*parts))
        sk_fail(vm, SNAKELET_OUT_OF_MEMORY, line, "Out of memory");
    parts = (sk_text *)sk_allocate(vm, table->count * sizeof(*parts), line, SK_HEAP_BYTES);
    for (i = 0; i < table->count; ++i) {
        entry = &table->entries[i];
        if (entry->key.type != SK_VALUE_NUMBER || entry->key.as.number < 0 ||
            entry->key.as.number >= (double)table->count)
            sk_fail(vm, SNAKELET_KEY_ERROR, line, "join needs consecutive numeric keys from 0");
    }
    for (i = 0; i < table->count; ++i) {
        entry = &table->entries[i];
        text = sk_require_string(vm, entry->value, line, "join table values must be strings");
        parts[(size_t)entry->key.as.number] = text;
        if (i)
            length = sk_text_add_size(vm, length, separator.length, line);
        length = sk_text_add_size(vm, length, text.length, line);
    }
    output = sk_alloc_text(vm, &text, length, line);
    for (i = 0; i < table->count; ++i) {
        if (i) {
            memcpy(output, separator.bytes, separator.length);
            output += separator.length;
        }
        memcpy(output, parts[i].bytes, parts[i].length);
        output += parts[i].length;
    }
    return sk_string(text);
}

static sk_value sk_replace_text(sk_vm *vm, const sk_value *arguments, size_t count, size_t line)
{
    sk_text text, old, replacement, result;
    size_t start = 0, end = 0, match, length = 0;
    char *output;
    sk_check_arity(vm, line, sk_static_text("replace"), 3, 3, count);
    text = sk_require_string(vm, arguments[0], line, "replace text must be a string");
    old = sk_require_string(vm, arguments[1], line, "replace search text must be a string");
    replacement = sk_require_string(vm, arguments[2], line, "replace replacement must be a string");
    if (sk_text_equal(old, replacement))
        return arguments[0];
    if (old.length == 0) {
        /* An empty pattern matches before and after every code point. */
        length = sk_text_add_size(vm, text.length, replacement.length, line);
        while (end < text.length) {
            end = sk_text_advance(text, end, 1);
            length = sk_text_add_size(vm, length, replacement.length, line);
        }
        output = sk_alloc_text(vm, &result, length, line);
        memcpy(output, replacement.bytes, replacement.length);
        output += replacement.length;
        while (start < text.length) {
            end = sk_text_advance(text, start, 1);
            memcpy(output, text.bytes + start, end - start);
            output += end - start;
            memcpy(output, replacement.bytes, replacement.length);
            output += replacement.length;
            start = end;
        }
        return sk_string(result);
    }
    while ((match = sk_text_find(text, old, end)) != (size_t)-1) {
        length = sk_text_add_size(vm, length, match - end, line);
        length = sk_text_add_size(vm, length, replacement.length, line);
        end = match + old.length;
    }
    if (end == 0)
        return arguments[0];
    length = sk_text_add_size(vm, length, text.length - end, line);
    output = sk_alloc_text(vm, &result, length, line);
    while ((match = sk_text_find(text, old, start)) != (size_t)-1) {
        memcpy(output, text.bytes + start, match - start);
        output += match - start;
        memcpy(output, replacement.bytes, replacement.length);
        output += replacement.length;
        start = match + old.length;
    }
    memcpy(output, text.bytes + start, text.length - start);
    return sk_string(result);
}

static double sk_extremum(sk_vm *vm, sk_type type, const sk_value *arguments,
                          size_t count, size_t line)
{
    double result, value;
    size_t i;
    sk_check_arity(vm, line, sk_static_text(type == SK_VALUE_MIN ? "min" : "max"),
                   2, (size_t)-1, count);
    result = sk_number(vm, arguments[0], line, "Expected a numeric argument");
    for (i = 1; i < count; ++i) {
        value = sk_number(vm, arguments[i], line, "Expected a numeric argument");
        if (type == SK_VALUE_MIN ? value < result : value > result)
            result = value;
    }
    return result;
}

static double sk_unary_math(sk_vm *vm, sk_type type, const sk_value *arguments,
                            size_t count, size_t line)
{
    static const char *const names[] = {"abs", "floor", "ceil", "sqrt", "sin", "cos"};
    const char *name = names[type - SK_VALUE_ABS];
    double value;
    sk_check_arity(vm, line, sk_static_text(name), 1, 1, count);
    if (arguments[0].type != SK_VALUE_NUMBER)
        sk_fail_parts(vm, SNAKELET_TYPE_ERROR, line, name, " expects a number, got ",
                      sk_type_name(arguments[0]), NULL, NULL, NULL);
    value = arguments[0].as.number;
    switch (type) {
    case SK_VALUE_ABS: return fabs(value);
    case SK_VALUE_FLOOR: return floor(value);
    case SK_VALUE_CEIL: return ceil(value);
    case SK_VALUE_SIN: return sin(value);
    case SK_VALUE_COS: return cos(value);
    default: /* SK_VALUE_SQRT */
        if (value < 0)
            sk_fail(vm, SNAKELET_VALUE_ERROR, line, "sqrt expects a non-negative number");
        return sqrt(value);
    }
}

static double sk_atan2(sk_vm *vm, const sk_value *arguments, size_t count, size_t line)
{
    double y, x;
    sk_check_arity(vm, line, sk_static_text("atan2"), 2, 2, count);
    y = sk_number(vm, arguments[0], line, "atan2 y must be a number");
    x = sk_number(vm, arguments[1], line, "atan2 x must be a number");
    return y == 0 && x == 0 ? 0 : atan2(y, x);
}

static sk_value sk_invoke(sk_vm *vm, sk_value function, const sk_value *arguments,
                          size_t count, size_t line)
{
    const sk_code *code;
    sk_binding *locals;
    sk_value result = sk_none();
    sk_roots roots;
    sk_program *program;
    size_t i;
    switch (function.type) {
    case SK_VALUE_PRINT:
        for (i = 0; i < count; ++i)
            sk_print_value(vm, arguments[i], line);
        sk_write(vm, "\n", 1, line);
        return result;
    case SK_VALUE_LEN:
        sk_check_arity(vm, line, sk_static_text("len"), 1, 1, count);
        if (arguments[0].type == SK_VALUE_STRING)
            return sk_numeric(SK_VALUE_NUMBER, (double)sk_text_length(arguments[0].as.string));
        if (arguments[0].type == SK_VALUE_TABLE)
            return sk_numeric(SK_VALUE_NUMBER, (double)arguments[0].as.table->count);
        sk_wrong_type(vm, line, "len expects a string or table", arguments[0]);
        return result;
    case SK_VALUE_KEYS:
        sk_check_arity(vm, line, sk_static_text("keys"), 1, 1, count);
        return sk_key_snapshot(vm, arguments[0], line, "keys expects a table");
    case SK_VALUE_STR: case SK_VALUE_TYPE: case SK_VALUE_TO_NUMBER:
        sk_check_arity(vm, line, sk_static_text(function.type == SK_VALUE_STR ? "str" :
                       function.type == SK_VALUE_TYPE ? "type" : "number"), 1, 1, count);
        if (function.type == SK_VALUE_STR)
            return sk_to_string(vm, arguments[0], line);
        if (function.type == SK_VALUE_TYPE)
            return sk_string(sk_static_text(sk_type_name(arguments[0])));
        if (arguments[0].type == SK_VALUE_NUMBER)
            return arguments[0];
        if (arguments[0].type != SK_VALUE_STRING)
            sk_wrong_type(vm, line, "number expects a string or number", arguments[0]);
        return sk_numeric(SK_VALUE_NUMBER, sk_parse_number(vm, arguments[0].as.string, line));
    case SK_VALUE_SUBSTR:
        return sk_substr(vm, arguments, count, line);
    case SK_VALUE_FIND:
        return sk_find_text(vm, arguments, count, line);
    case SK_VALUE_SPLIT:
        return sk_split_text(vm, arguments, count, line);
    case SK_VALUE_JOIN:
        return sk_join_text(vm, arguments, count, line);
    case SK_VALUE_REPLACE:
        return sk_replace_text(vm, arguments, count, line);
    case SK_VALUE_TRIM:
        return sk_trim_text(vm, arguments, count, line);
    case SK_VALUE_MIN: case SK_VALUE_MAX:
        return sk_numeric(SK_VALUE_NUMBER, sk_extremum(vm, function.type, arguments, count, line));
    case SK_VALUE_ABS: case SK_VALUE_FLOOR: case SK_VALUE_CEIL:
    case SK_VALUE_SQRT: case SK_VALUE_SIN: case SK_VALUE_COS:
        return sk_numeric(SK_VALUE_NUMBER, sk_unary_math(vm, function.type, arguments, count, line));
    case SK_VALUE_ATAN2:
        return sk_numeric(SK_VALUE_NUMBER, sk_atan2(vm, arguments, count, line));
    default: break;
    }
    if (function.type != SK_VALUE_FUNCTION && function.type != SK_VALUE_NATIVE)
        sk_wrong_type(vm, line, "Can only call a function", function);
    if (vm->call_depth == SK_MAX_DEPTH)
        sk_fail(vm, SNAKELET_RUNTIME_ERROR, line, "Too many nested calls");
    ++vm->call_depth;
    if (function.type == SK_VALUE_NATIVE) {
        result = sk_call_native(vm, function, arguments, count, line);
        --vm->call_depth;
        return result;
    }
    code = function.as.function->code;
    sk_check_arity(vm, line, code->name, code->required, code->arity, count);
    program = vm->program;
    sk_push_roots(vm, &roots);
    roots.program = program;
    vm->program = function.as.function->program;
    locals = function.as.function->locals;
    for (i = 0; i < code->arity; ++i) {
        result = i < count ? arguments[i] : function.as.function->defaults[i - code->required];
        locals = sk_declare(vm, locals, code->parameters[i], result, line);
    }
    result = sk_none();
    sk_execute(vm, locals, code, &result, NULL);
    vm->program = program;
    vm->roots = roots.previous;
    --vm->call_depth;
    return result;
}

static void sk_call_from_stack(sk_vm *vm, size_t count, size_t line)
{
    sk_value arguments[SK_MAX_ARGUMENTS];
    size_t first = vm->stack_count - count - 1;
    size_t i;
    sk_value result;
    for (i = 0; i < count; ++i)
        arguments[i] = vm->stack[first + i + 1];
    result = sk_invoke(vm, vm->stack[first], arguments, count, line);
    vm->stack[first] = result;
    vm->stack_count = first + 1;
}

static sk_value sk_concat(sk_vm *vm, sk_text left, sk_text right, size_t line)
{
    sk_text text;
    char *bytes;
    size_t length;
    if (left.length == 0)
        return sk_string(right);
    if (right.length == 0)
        return sk_string(left);
    length = sk_text_add_size(vm, left.length, right.length, line);
    bytes = sk_alloc_text(vm, &text, length, line);
    memcpy(bytes, left.bytes, left.length);
    memcpy(bytes + left.length, right.bytes, right.length);
    return sk_string(text);
}

static const char *sk_numeric_operator(sk_token_kind op)
{
    switch (op) {
    case SK_LT: return "'<'";
    case SK_LE: return "'<='";
    case SK_GT: return "'>'";
    case SK_GE: return "'>='";
    case SK_PLUS: return "'+'";
    case SK_MINUS: return "'-'";
    case SK_STAR: return "'*'";
    case SK_SLASH: return "'/'";
    default: return "'%'";
    }
}

static sk_value sk_binary_value(sk_vm *vm, sk_token_kind op,
                                sk_value left, sk_value right, size_t line)
{
    sk_table *table;
    double a, b, result;
    switch (op) {
    case SK_EQ: return sk_numeric(SK_VALUE_BOOL, sk_value_equal(left, right));
    case SK_NE: return sk_numeric(SK_VALUE_BOOL, !sk_value_equal(left, right));
    case SK_IN: case SK_NOT_IN:
        table = sk_require_table(vm, right, line, op == SK_IN ?
                                 "Right operand of 'in' must be a table" :
                                 "Right operand of 'not in' must be a table");
        sk_check_key(vm, left, line);
        if (op == SK_IN)
            return sk_numeric(SK_VALUE_BOOL, sk_find(table, left) != NULL);
        return sk_numeric(SK_VALUE_BOOL, sk_find(table, left) == NULL);
    default: break;
    }
    if (op == SK_PLUS && left.type == SK_VALUE_STRING && right.type == SK_VALUE_STRING)
        return sk_concat(vm, left.as.string, right.as.string, line);
    if (left.type != SK_VALUE_NUMBER || right.type != SK_VALUE_NUMBER)
        sk_fail_parts(vm, SNAKELET_TYPE_ERROR, line, "Operator ", sk_numeric_operator(op),
                      " cannot use ", sk_type_name(left), " and ", sk_type_name(right));
    a = left.as.number;
    b = right.as.number;
    switch (op) {
    case SK_LT: return sk_numeric(SK_VALUE_BOOL, a < b);
    case SK_LE: return sk_numeric(SK_VALUE_BOOL, a <= b);
    case SK_GT: return sk_numeric(SK_VALUE_BOOL, a > b);
    case SK_GE: return sk_numeric(SK_VALUE_BOOL, a >= b);
    case SK_PLUS: result = a + b; break;
    case SK_MINUS: result = a - b; break;
    case SK_STAR: result = a * b; break;
    default:
        if (b == 0)
            sk_fail(vm, SNAKELET_ZERO_DIVISION_ERROR, line, op == SK_SLASH ? "Division by zero" : "Remainder by zero");
        if (op == SK_SLASH) {
            result = a / b;
        } else {
            result = fmod(a, b);
            if (result != 0 && (result < 0) != (b < 0))
                result += b;
        }
        break;
    }
    if (!(result >= -DBL_MAX && result <= DBL_MAX))
        sk_fail(vm, SNAKELET_VALUE_ERROR, line, "Number is out of range");
    return sk_numeric(SK_VALUE_NUMBER, result);
}

static sk_entry *sk_require_entry(sk_vm *vm, sk_table *table, sk_value key, size_t line)
{
    sk_entry *entry = sk_find(table, key);
    if (entry == NULL) {
        char preview[SK_PREVIEW_SIZE], number[SK_NUMBER_TEXT_SIZE];
        const char *name = key.type == SK_VALUE_STRING ? sk_quote(key.as.string, preview) :
            sk_format_value(vm, key, number, 1, line).bytes;
        sk_fail_parts(vm, SNAKELET_KEY_ERROR, line, "Table has no key ", name, NULL, NULL, NULL, NULL);
    }
    return entry;
}

static void sk_undefined_name(sk_vm *vm, sk_text name, size_t line)
{
    static const char prefix[] = "Undefined name '";
    sk_fault fault;
    char *message;
    if (name.length > (size_t)-1 - sizeof(prefix))
        sk_fail(vm, SNAKELET_OUT_OF_MEMORY, line, "Out of memory");
    fault.status = SNAKELET_NAME_ERROR;
    fault.line = line;
    fault.program = vm->program;
    message = sk_alloc_text(vm, &fault.message, sizeof(prefix) + name.length, line);
    memcpy(message, prefix, sizeof(prefix) - 1);
    memcpy(message + sizeof(prefix) - 1, name.bytes, name.length);
    message[fault.message.length - 1] = '\'';
    sk_throw(vm, fault);
}

static sk_value sk_load_name(sk_vm *vm, sk_binding *locals, sk_text name, size_t line)
{
    sk_binding *binding = sk_find_local(locals, name);
    sk_entry *entry;
    if (binding)
        return binding->value;
    entry = sk_find(sk_script_globals(vm), sk_string(name));
    if (!entry)
        entry = sk_find(&vm->host_globals, sk_string(name));
    if (!entry)
        sk_undefined_name(vm, name, line);
    return entry->value;
}

static sk_table *sk_new_table(sk_vm *vm, size_t line)
{
    sk_table *table = (sk_table *)sk_allocate(vm, sizeof(*table), line, SK_HEAP_TABLE);
    table->entries = NULL;
    table->count = table->capacity = 0;
    return table;
}

static void sk_import_module(sk_vm *vm, sk_text name, size_t line);

static void sk_delete_entry(sk_table *table, sk_entry *entry)
{
    size_t index = (size_t)(entry - table->entries);
    --table->count;
    if (index < table->count)
        memmove(entry, entry + 1, (table->count - index) * sizeof(*entry));
}

/* Operands are stored in the same rooted stack as C API values. Native
 * calls expose a separate stack window above these operands. */
static int sk_execute(sk_vm *vm, sk_binding *locals, const sk_code *code,
                      sk_value *result, sk_binding **session)
{
    size_t base = vm->stack_count;
    sk_binding *scopes[SK_MAX_DEPTH];
    unsigned int scopes_used = 0;
    const sk_instruction *ip = code->instructions;
    const sk_instruction *instruction;
    sk_roots roots;
    sk_value value, key, object;
    sk_table *table;
    sk_function *function;
    sk_fault fault;
    size_t line, default_count, key_index;
    int returned = 0;
    double start, stop, step;

    sk_push_roots(vm, &roots);
    roots.values = result;
    roots.count = 1;
    for (;;) {
        instruction = ip++;
        line = instruction->line;
        switch (instruction->op) {
        case SK_OP_TICK:
            roots.locals = locals;
            sk_collect_if_needed(vm);
            break;
        case SK_OP_CONSTANT:
            sk_push(vm, instruction->as.constant, line);
            break;
        case SK_OP_LOAD:
            sk_push(vm, sk_load_name(vm, locals, instruction->as.name, line), line);
            break;
        case SK_OP_TABLE:
            value.type = SK_VALUE_TABLE;
            value.as.table = sk_new_table(vm, line);
            sk_push(vm, value, line);
            break;
        case SK_OP_ITEM:
            value = vm->stack[--vm->stack_count];
            table = vm->stack[vm->stack_count - 1].as.table;
            key = sk_numeric(SK_VALUE_NUMBER, (double)table->count);
            sk_append(vm, table, key, value, line);
            break;
        case SK_OP_GET:
        case SK_OP_SET:
        case SK_OP_DELETE:
            key = vm->stack[--vm->stack_count];
            object = vm->stack[--vm->stack_count];
            table = sk_require_table(vm, object, line, "Can only index a table");
            sk_check_key(vm, key, line);
            if (instruction->op == SK_OP_GET) {
                sk_push(vm, sk_require_entry(vm, table, key, line)->value, line);
            } else if (instruction->op == SK_OP_SET) {
                value = vm->stack[--vm->stack_count];
                sk_store(vm, table, key, value, line);
            } else {
                sk_delete_entry(table, sk_require_entry(vm, table, key, line));
            }
            break;
        case SK_OP_CALL:
            roots.locals = locals;
            sk_call_from_stack(vm, instruction->as.index, line);
            break;
        case SK_OP_POP:
            --vm->stack_count;
            break;
        case SK_OP_SHOW:
            value = vm->stack[vm->stack_count - 1];
            if (value.type != SK_VALUE_NONE) {
                sk_print_value(vm, value, line);
                sk_write(vm, "\n", 1, line);
            }
            --vm->stack_count;
            break;
        case SK_OP_UNARY:
            value = vm->stack[vm->stack_count - 1];
            if (instruction->as.operation == SK_NOT)
                value = sk_numeric(SK_VALUE_BOOL, !sk_truth(value));
            else
                value = sk_numeric(SK_VALUE_NUMBER, -sk_number(vm, value, line, "Unary '-' expects a number"));
            vm->stack[vm->stack_count - 1] = value;
            break;
        case SK_OP_BINARY:
            value = vm->stack[--vm->stack_count];
            object = vm->stack[vm->stack_count - 1];
            vm->stack[vm->stack_count - 1] = sk_binary_value(vm, instruction->as.operation,
                                                             object, value, line);
            break;
        case SK_OP_SHORT_AND:
        case SK_OP_SHORT_OR:
            value = vm->stack[vm->stack_count - 1];
            if (sk_truth(value) == (instruction->op == SK_OP_SHORT_OR))
                ip = code->instructions + instruction->as.index;
            else
                --vm->stack_count;
            break;
        case SK_OP_IF_FALSE:
            if (!sk_truth(vm->stack[--vm->stack_count]))
                ip = code->instructions + instruction->as.index;
            break;
        case SK_OP_JUMP:
            ip = code->instructions + instruction->as.index;
            break;
        case SK_OP_SCOPE:
            scopes[scopes_used++] = locals;
            break;
        case SK_OP_LEAVE:
            locals = scopes[--scopes_used];
            break;
        case SK_OP_LOCAL:
            value = vm->stack[--vm->stack_count];
            locals = sk_declare(vm, locals, instruction->as.name, value, line);
            if (session && scopes_used == 0)
                *session = locals;
            break;
        case SK_OP_STORE:
            sk_assign_name(vm, locals, instruction->as.name, vm->stack[--vm->stack_count], line);
            break;
        case SK_OP_IMPORT:
            roots.locals = locals;
            sk_import_module(vm, instruction->as.name, line);
            break;
        case SK_OP_CLOSURE:
            function = (sk_function *)sk_allocate(vm, sizeof(*function), line, SK_HEAP_FUNCTION);
            function->code = instruction->as.closure.code;
            function->program = vm->program;
            function->defaults = NULL;
            default_count = function->code->arity - function->code->required;
            if (default_count) {
                function->defaults = (sk_value *)sk_allocate(vm, default_count * sizeof(sk_value),
                                                              line, SK_HEAP_BYTES);
                vm->stack_count -= default_count;
                memcpy(function->defaults, vm->stack + vm->stack_count,
                       default_count * sizeof(sk_value));
            }
            value.type = SK_VALUE_FUNCTION;
            value.as.function = function;
            if (instruction->as.closure.local)
                locals = sk_declare(vm, locals, instruction->as.closure.name, value, line);
            else
                sk_assign_name(vm, locals, instruction->as.closure.name, value, line);
            function->locals = locals;
            break;
        case SK_OP_INTEGER:
            sk_integer(vm, vm->stack[vm->stack_count - 1], line, instruction->as.description);
            break;
        case SK_OP_RANGE_STEP:
            if (sk_integer(vm, vm->stack[vm->stack_count - 1], line, "range step") == 0)
                sk_fail(vm, SNAKELET_VALUE_ERROR, line, "Range step cannot be zero");
            break;
        case SK_OP_KEYS:
            value = sk_key_snapshot(vm, vm->stack[vm->stack_count - 1], line,
                                    "Can only iterate over a table");
            vm->stack[vm->stack_count - 1] = value;
            sk_push(vm, sk_numeric(SK_VALUE_NUMBER, 0), line);
            break;
        case SK_OP_KEY_NEXT:
        case SK_OP_RANGE_NEXT:
            if (instruction->op == SK_OP_KEY_NEXT) {
                table = vm->stack[vm->stack_count - 2].as.table;
                key_index = (size_t)vm->stack[vm->stack_count - 1].as.number;
                if (key_index == table->count) {
                    vm->stack_count -= 2;
                    ip = code->instructions + instruction->as.iteration.end;
                    break;
                }
                value = table->entries[key_index].value;
                vm->stack[vm->stack_count - 1].as.number = (double)(key_index + 1);
            } else {
                start = vm->stack[vm->stack_count - 3].as.number;
                stop = vm->stack[vm->stack_count - 2].as.number;
                step = vm->stack[vm->stack_count - 1].as.number;
                if (step > 0 ? start >= stop : start <= stop) {
                    vm->stack_count -= 3;
                    ip = code->instructions + instruction->as.iteration.end;
                    break;
                }
                value = sk_numeric(SK_VALUE_NUMBER, start);
                vm->stack[vm->stack_count - 3].as.number = start + step;
            }
            roots.locals = locals;
            sk_collect_if_needed(vm);
            scopes[scopes_used++] = locals;
            if (instruction->as.iteration.local)
                locals = sk_declare(vm, locals, instruction->as.iteration.name, value, line);
            else
                sk_set_global(vm, instruction->as.iteration.name, value, line);
            break;
        case SK_OP_TRY:
            roots.locals = locals;
            returned = sk_execute_attempt(vm, locals, instruction->as.attempt, line, result);
            if (returned)
                goto finished;
            break;
        case SK_OP_RAISE:
            value = vm->stack[--vm->stack_count];
            if (value.type != SK_VALUE_STRING)
                sk_wrong_type(vm, line, "raise expects a string", value);
            fault.status = SNAKELET_RUNTIME_ERROR;
            fault.line = line;
            fault.message = value.as.string;
            fault.program = vm->program;
            sk_throw(vm, fault);
            break;
        case SK_OP_RERAISE:
            sk_throw(vm, *vm->caught_fault);
            break;
        case SK_OP_RETURN:
            *result = vm->stack[--vm->stack_count];
            returned = 1;
            goto finished;
        case SK_OP_END:
            goto finished;
        }
    }
finished:
    vm->stack_count = base;
    vm->roots = roots.previous;
    return returned;
}

static void sk_run_source(sk_vm *vm, const char *name, const char *source, size_t length,
                          int interactive, sk_table *globals)
{
    sk_parser parser;
    sk_stmt *statements;
    const sk_code *code;
    sk_value result = sk_none();
    char *copy;
    size_t name_length;
    sk_program *program;
    sk_roots roots;

    if (!source)
        sk_fail(vm, SNAKELET_VALUE_ERROR, 0, "Expected a source buffer");
    memset(&parser, 0, sizeof(parser));
    parser.vm = vm;
    program = (sk_program *)sk_allocate(vm, sizeof(*program), 0, SK_HEAP_PROGRAM);
    program->storage = NULL;
    program->syntax = NULL;
    program->name = NULL;
    program->globals = globals;
    sk_push_roots(vm, &roots);
    roots.program = vm->program;
    vm->program = program;
    if (name) {
        name_length = strlen(name);
        if (name_length >= sizeof(((snakelet_error *)0)->source))
            name_length = sizeof(((snakelet_error *)0)->source) - 1;
        copy = (char *)sk_program_alloc(vm, &program->storage, name_length + 1, 0);
        memcpy(copy, name, name_length);
        copy[name_length] = '\0';
        program->name = copy;
    }
    parser.program = program;
    copy = (char *)sk_program_alloc(vm, &program->storage, length ? length : 1, 0);
    memcpy(copy, source, length);
    source = copy;
    parser.cursor = source;
    parser.end = source + length;
    parser.line = 1;
    parser.at_line_start = 1;
    parser.interactive = interactive;
    sk_advance(&parser);
    statements = sk_parse_statements(&parser);
    sk_expect(&parser, SK_EOF, "Unexpected end of block");
    code = sk_compile_code(vm, program, statements, NULL);
    sk_free_blocks(vm, &program->syntax);

    if (interactive)
        sk_execute(vm, vm->interactive_locals, code, &result, &vm->interactive_locals);
    else
        sk_execute(vm, NULL, code, &result, NULL);
    vm->program = roots.program;
    vm->roots = roots.previous;
}

/* Public operations which may allocate run behind a host error boundary. */
typedef enum sk_host_action {
    SK_HOST_PUSH, SK_HOST_STRING, SK_HOST_TABLE, SK_HOST_GLOBAL,
    SK_HOST_GET_KEY, SK_HOST_SET_KEY, SK_HOST_EVAL, SK_HOST_INTERACTIVE, SK_HOST_CALL,
    SK_HOST_MODULE
} sk_host_action;

typedef struct sk_host_request {
    sk_host_action action;
    sk_value value;
    sk_value key;
    sk_table *table;
    const char *bytes;
    const char *name;
    size_t count;
    size_t line;
} sk_host_request;

static void sk_copy_error(snakelet_error *error, sk_fault fault)
{
    size_t length = fault.message.length;
    if (!error)
        return;
    if (length >= sizeof(error->detail))
        length = sizeof(error->detail) - 1;
    memcpy(error->detail, fault.message.bytes, length);
    error->detail[length] = '\0';
    error->line = fault.line;
    error->message = error->detail;
    error->source[0] = '\0';
    if (fault.program && fault.program->name)
        strcpy(error->source, fault.program->name);
}

static void sk_module_error(sk_vm *vm, const char *prefix, sk_text name, size_t line)
{
    sk_fault fault;
    size_t length = strlen(prefix);
    char *message = sk_alloc_text(vm, &fault.message,
                                  sk_text_add_size(vm, length, name.length, line), line);
    memcpy(message, prefix, length);
    memcpy(message + length, name.bytes, name.length);
    fault.status = SNAKELET_RUNTIME_ERROR;
    fault.line = line;
    fault.program = vm->program;
    sk_throw(vm, fault);
}

static void sk_load_module(sk_vm *vm, const sk_host_request *request)
{
    sk_import_frame frame;
    sk_table *globals;
    sk_text name = sk_static_text(request->name);
    size_t top = vm->stack_count;
    size_t base = vm->stack_base;
    unsigned int depth = vm->call_depth;
    snakelet_status status;
    sk_entry *exported;
    sk_value source;
    sk_fault fault;

    frame.name = name;
    frame.previous = vm->imports;
    vm->imports = &frame;
    if (depth == SK_MAX_DEPTH)
        sk_module_error(vm, "Too many nested imports while loading ", name, request->line);
    vm->call_depth = depth + 1;
    vm->stack_base = top;
    status = vm->module_loader(vm, request->name, vm->module_context);
    vm->stack_base = base;
    source = vm->stack_count > top ? vm->stack[vm->stack_count - 1] : sk_none();
    if (status == SNAKELET_OUT_OF_MEMORY)
        sk_fail(vm, status, request->line, "Out of memory");
    if (status != SNAKELET_OK) {
        if (source.type != SK_VALUE_STRING)
            sk_module_error(vm, "Cannot load module ", name, request->line);
        fault.status = SNAKELET_RUNTIME_ERROR;
        fault.line = request->line;
        fault.program = vm->program;
        fault.message = source.as.string;
        sk_throw(vm, fault);
    }
    if (vm->stack_count != top + 1 || source.type != SK_VALUE_STRING)
        sk_module_error(vm, "Module loader must supply source text for ", name, request->line);
    globals = sk_new_table(vm, request->line);
    sk_run_source(vm, request->name, source.as.string.bytes, source.as.string.length, 0, globals);
    exported = sk_find(globals, sk_string(name));
    if (!exported || exported->value.type != SK_VALUE_TABLE)
        sk_module_error(vm, "Module must define a global table named ", name, request->line);
    sk_set_named(vm, &vm->modules, name, exported->value, request->line);
    vm->stack_count = top;
    vm->imports = frame.previous;
}

static void sk_host_execute(sk_vm *vm, const sk_host_request *request)
{
    sk_value value;
    sk_table *table;
    sk_text text;
    switch (request->action) {
    case SK_HOST_PUSH:
        sk_push(vm, request->value, 0);
        break;
    case SK_HOST_STRING:
        text = sk_copy_text(vm, request->bytes, request->count);
        sk_push(vm, sk_string(text), 0);
        break;
    case SK_HOST_TABLE:
        table = (sk_table *)sk_allocate(vm, sizeof(*table), 0, SK_HEAP_TABLE);
        table->entries = NULL;
        table->count = table->capacity = 0;
        value.type = SK_VALUE_TABLE;
        value.as.table = table;
        sk_push(vm, value, 0);
        break;
    case SK_HOST_GLOBAL:
        text.bytes = request->bytes;
        text.length = request->count;
        text.owner = NULL;
        sk_set_named(vm, &vm->host_globals, text, request->value, 0);
        {
            sk_entry *global = sk_find(&vm->globals, sk_string(text));
            if (global)
                global->value = request->value;
        }
        break;
    case SK_HOST_SET_KEY:
        sk_check_key(vm, request->key, 0);
        sk_store(vm, request->table, request->key, request->value, 0);
        break;
    case SK_HOST_GET_KEY:
        sk_check_key(vm, request->key, 0);
        sk_push(vm, sk_require_entry(vm, request->table, request->key, 0)->value, 0);
        break;
    case SK_HOST_EVAL: case SK_HOST_INTERACTIVE:
        sk_run_source(vm, request->name, request->bytes, request->count,
                      request->action == SK_HOST_INTERACTIVE, NULL);
        break;
    case SK_HOST_MODULE:
        sk_load_module(vm, request);
        break;
    case SK_HOST_CALL:
        sk_call_from_stack(vm, request->count, 0);
        break;
    }
}

static snakelet_status sk_host_protect(sk_vm *vm, const sk_host_request *request,
                                      snakelet_error *error)
{
    jmp_buf target;
    jmp_buf *previous = vm->failure;
    jmp_buf *handler = vm->script_handler;
    const sk_fault *caught = vm->caught_fault;
    size_t top = vm->stack_count;
    size_t base = vm->stack_base;
    unsigned int depth = vm->call_depth;
    sk_roots *roots = vm->roots;
    sk_program *program = vm->program;
    sk_import_frame *imports = vm->imports;
    sk_roots saved_fault;
    snakelet_status status = SNAKELET_OK;
    if (error) {
        error->line = 0;
        error->message = NULL;
        error->source[0] = '\0';
    }
    vm->failure = &target;
    vm->script_handler = NULL;
    vm->caught_fault = NULL;
    sk_push_roots(vm, &saved_fault);
    saved_fault.fault = caught;
    if (setjmp(target) == 0) {
        sk_host_execute(vm, request);
    } else {
        status = vm->fault.status;
        sk_copy_error(error, vm->fault);
        vm->stack_count = top;
    }
    vm->failure = previous;
    vm->script_handler = handler;
    vm->caught_fault = caught;
    vm->roots = roots;
    vm->program = program;
    vm->imports = imports;
    vm->stack_base = base;
    vm->call_depth = depth;
    if (request->action == SK_HOST_EVAL || request->action == SK_HOST_INTERACTIVE ||
        request->action == SK_HOST_CALL)
        sk_collect_if_needed(vm);
    return status;
}

static void sk_import_module(sk_vm *vm, sk_text name, size_t line)
{
    sk_entry *entry = sk_find(&vm->modules, sk_string(name));
    sk_import_frame *frame;
    sk_host_request request;
    sk_text terminated;
    char *bytes;
    if (!entry) {
        entry = sk_find(&vm->host_globals, sk_string(name));
        if (!entry || entry->value.type != SK_VALUE_TABLE) {
            for (frame = vm->imports; frame; frame = frame->previous) {
                if (sk_text_equal(name, frame->name))
                    sk_module_error(vm, "Circular import of module ", name, line);
            }
            if (!vm->module_loader)
                sk_module_error(vm, "No module loader for ", name, line);
            bytes = sk_alloc_text(vm, &terminated, sk_text_add_size(vm, name.length, 1, line), line);
            memcpy(bytes, name.bytes, name.length);
            bytes[name.length] = '\0';
            sk_push(vm, sk_string(terminated), line);
            request.action = SK_HOST_MODULE;
            request.name = bytes;
            request.line = line;
            if (sk_host_protect(vm, &request, NULL) != SNAKELET_OK)
                sk_throw(vm, vm->fault);
            --vm->stack_count;
            entry = sk_find(&vm->modules, sk_string(name));
        }
    }
    sk_set_global(vm, name, entry->value, line);
}

void snakelet_set_module_loader(snakelet_vm *vm, snakelet_module_loader loader, void *context)
{
    vm->module_loader = loader;
    vm->module_context = context;
}

static void *sk_libc_alloc(void *context, void *block, size_t old_size, size_t new_size)
{
    (void)context;
    (void)old_size;
    if (new_size == 0) {
        free(block);
        return NULL;
    }
    return realloc(block, new_size);
}

snakelet_vm *snakelet_open(snakelet_write_fn write, void *context)
{
    return snakelet_open_with_allocator(write, context, NULL, NULL);
}

snakelet_vm *snakelet_open_with_allocator(snakelet_write_fn write, void *context,
                                         snakelet_alloc_fn allocate, void *alloc_context)
{
    static const struct {
        const char *name;
        sk_type type;
    } builtins[] = {
        {"len", SK_VALUE_LEN}, {"print", SK_VALUE_PRINT}, {"keys", SK_VALUE_KEYS},
        {"str", SK_VALUE_STR}, {"number", SK_VALUE_TO_NUMBER}, {"type", SK_VALUE_TYPE},
        {"substr", SK_VALUE_SUBSTR}, {"find", SK_VALUE_FIND}, {"split", SK_VALUE_SPLIT},
        {"join", SK_VALUE_JOIN}, {"replace", SK_VALUE_REPLACE}, {"trim", SK_VALUE_TRIM},
        {"min", SK_VALUE_MIN}, {"max", SK_VALUE_MAX}, {"abs", SK_VALUE_ABS},
        {"floor", SK_VALUE_FLOOR}, {"ceil", SK_VALUE_CEIL}, {"sqrt", SK_VALUE_SQRT},
        {"sin", SK_VALUE_SIN}, {"cos", SK_VALUE_COS}, {"atan2", SK_VALUE_ATAN2}
    };
    sk_vm *vm;
    sk_host_request request;
    size_t i;
    if (!allocate)
        allocate = sk_libc_alloc;
    vm = (sk_vm *)allocate(alloc_context, NULL, 0, sizeof(*vm));
    if (!vm)
        return NULL;
    memset(vm, 0, sizeof(*vm));
    vm->allocate = allocate;
    vm->alloc_context = alloc_context;
    vm->collect_at = 32768u;
    vm->write = write;
    vm->context = context;
    request.action = SK_HOST_GLOBAL;
    for (i = 0; i < sizeof(builtins) / sizeof(builtins[0]); ++i) {
        request.bytes = builtins[i].name;
        request.count = strlen(request.bytes);
        request.value = sk_numeric(builtins[i].type, 0);
        if (sk_host_protect(vm, &request, NULL) != SNAKELET_OK) {
            snakelet_close(vm);
            return NULL;
        }
    }
    return vm;
}

void snakelet_close(snakelet_vm *vm)
{
    sk_allocation *allocation;
    if (!vm)
        return;
    while (vm->references)
        snakelet_release(vm, vm->references);
    while (vm->allocations) {
        allocation = vm->allocations;
        vm->allocations = allocation->header.next;
        sk_free_allocation(vm, allocation);
    }
    if (vm->stack)
        vm->allocate(vm->alloc_context, vm->stack, vm->stack_capacity * sizeof(*vm->stack), 0);
    vm->allocate(vm->alloc_context, vm, sizeof(*vm), 0);
}

snakelet_status snakelet_eval(snakelet_vm *vm, const char *source, size_t length,
                              snakelet_error *error)
{
    return snakelet_eval_named(vm, NULL, source, length, error);
}

snakelet_status snakelet_eval_named(snakelet_vm *vm, const char *name,
                                    const char *source, size_t length, snakelet_error *error)
{
    sk_host_request request;
    request.action = SK_HOST_EVAL;
    request.bytes = source;
    request.name = name;
    request.count = length;
    return sk_host_protect(vm, &request, error);
}

snakelet_status snakelet_eval_interactive(snakelet_vm *vm, const char *source,
                                          size_t length, snakelet_error *error)
{
    sk_host_request request;
    request.action = SK_HOST_INTERACTIVE;
    request.bytes = source;
    request.name = "<stdin>";
    request.count = length;
    return sk_host_protect(vm, &request, error);
}

snakelet_status snakelet_call(snakelet_vm *vm, size_t arguments, snakelet_error *error)
{
    sk_host_request request;
    sk_fault fault;
    if (arguments > SK_MAX_ARGUMENTS || arguments >= snakelet_top(vm)) {
        fault.status = SNAKELET_VALUE_ERROR;
        fault.line = 0;
        fault.message.owner = NULL;
        fault.program = NULL;
        fault.message.bytes = "Expected a function and its arguments on the stack";
        fault.message.length = strlen(fault.message.bytes);
        sk_copy_error(error, fault);
        return fault.status;
    }
    request.action = SK_HOST_CALL;
    request.count = arguments;
    return sk_host_protect(vm, &request, error);
}

size_t snakelet_top(const snakelet_vm *vm)
{
    return vm->stack_count - vm->stack_base;
}

snakelet_status snakelet_pop(snakelet_vm *vm, size_t count)
{
    if (count > snakelet_top(vm))
        return SNAKELET_VALUE_ERROR;
    vm->stack_count -= count;
    return SNAKELET_OK;
}

static const sk_value *sk_at(const sk_vm *vm, size_t index)
{
    if (index >= snakelet_top(vm))
        return NULL;
    return &vm->stack[vm->stack_base + index];
}

snakelet_status snakelet_type_at(const snakelet_vm *vm, size_t index, snakelet_type *type)
{
    const sk_value *value = sk_at(vm, index);
    if (!value || !type)
        return SNAKELET_VALUE_ERROR;
    switch (value->type) {
    case SK_VALUE_NONE: *type = SNAKELET_NONE; break;
    case SK_VALUE_BOOL: *type = SNAKELET_BOOL; break;
    case SK_VALUE_NUMBER: *type = SNAKELET_NUMBER; break;
    case SK_VALUE_STRING: *type = SNAKELET_STRING; break;
    case SK_VALUE_TABLE: *type = SNAKELET_TABLE; break;
    case SK_VALUE_HANDLE: *type = SNAKELET_HANDLE; break;
    default: *type = SNAKELET_FUNCTION; break;
    }
    return SNAKELET_OK;
}

static snakelet_status sk_typed_at(const sk_vm *vm, size_t index, sk_type type, sk_value *out)
{
    const sk_value *value = sk_at(vm, index);
    if (!value)
        return SNAKELET_VALUE_ERROR;
    if (value->type != type)
        return SNAKELET_TYPE_ERROR;
    *out = *value;
    return SNAKELET_OK;
}

snakelet_status snakelet_number_at(const snakelet_vm *vm, size_t index, double *number)
{
    sk_value value;
    snakelet_status status = sk_typed_at(vm, index, SK_VALUE_NUMBER, &value);
    if (!number)
        return SNAKELET_VALUE_ERROR;
    if (status == SNAKELET_OK)
        *number = value.as.number;
    return status;
}

snakelet_status snakelet_bool_at(const snakelet_vm *vm, size_t index, int *boolean)
{
    sk_value value;
    snakelet_status status = sk_typed_at(vm, index, SK_VALUE_BOOL, &value);
    if (!boolean)
        return SNAKELET_VALUE_ERROR;
    if (status == SNAKELET_OK)
        *boolean = value.as.number != 0;
    return status;
}

snakelet_status snakelet_string_at(const snakelet_vm *vm, size_t index,
                                   const char **bytes, size_t *length)
{
    sk_value value;
    snakelet_status status = sk_typed_at(vm, index, SK_VALUE_STRING, &value);
    if (!bytes || !length)
        return SNAKELET_VALUE_ERROR;
    if (status == SNAKELET_OK) {
        *bytes = value.as.string.bytes;
        *length = value.as.string.length;
    }
    return status;
}

snakelet_status snakelet_handle_at(const snakelet_vm *vm, size_t index, void **handle)
{
    sk_value value;
    snakelet_status status = sk_typed_at(vm, index, SK_VALUE_HANDLE, &value);
    if (!handle)
        return SNAKELET_VALUE_ERROR;
    if (status == SNAKELET_OK)
        *handle = value.as.handle;
    return status;
}

static snakelet_status sk_host_push(sk_vm *vm, sk_value value)
{
    sk_host_request request;
    request.action = SK_HOST_PUSH;
    request.value = value;
    return sk_host_protect(vm, &request, NULL);
}

snakelet_status snakelet_push_none(snakelet_vm *vm)
{
    return sk_host_push(vm, sk_none());
}

snakelet_status snakelet_push_copy(snakelet_vm *vm, size_t index)
{
    const sk_value *value = sk_at(vm, index);
    return value ? sk_host_push(vm, *value) : SNAKELET_VALUE_ERROR;
}

snakelet_status snakelet_push_bool(snakelet_vm *vm, int boolean)
{
    return sk_host_push(vm, sk_numeric(SK_VALUE_BOOL, boolean != 0));
}

snakelet_status snakelet_push_number(snakelet_vm *vm, double number)
{
    if (!(number >= -DBL_MAX && number <= DBL_MAX))
        return SNAKELET_VALUE_ERROR;
    return sk_host_push(vm, sk_numeric(SK_VALUE_NUMBER, number));
}

snakelet_status snakelet_push_string(snakelet_vm *vm, const char *bytes, size_t length)
{
    sk_host_request request;
    if (!bytes)
        return SNAKELET_VALUE_ERROR;
    request.action = SK_HOST_STRING;
    request.bytes = bytes;
    request.count = length;
    return sk_host_protect(vm, &request, NULL);
}

snakelet_status snakelet_push_handle(snakelet_vm *vm, void *handle)
{
    sk_value value;
    value.type = SK_VALUE_HANDLE;
    value.as.handle = handle;
    return sk_host_push(vm, value);
}

snakelet_status snakelet_push_native(snakelet_vm *vm, snakelet_native_fn native, void *context)
{
    sk_value value;
    if (!native)
        return SNAKELET_VALUE_ERROR;
    value.type = SK_VALUE_NATIVE;
    value.as.native.call = native;
    value.as.native.context = context;
    return sk_host_push(vm, value);
}

snakelet_status snakelet_push_table(snakelet_vm *vm)
{
    sk_host_request request;
    request.action = SK_HOST_TABLE;
    return sk_host_protect(vm, &request, NULL);
}

snakelet_status snakelet_get_global(snakelet_vm *vm, const char *name)
{
    sk_entry *entry;
    sk_text text;
    if (!name)
        return SNAKELET_VALUE_ERROR;
    text.owner = NULL;
    text.bytes = name;
    text.length = strlen(name);
    entry = sk_find(&vm->globals, sk_string(text));
    if (!entry)
        entry = sk_find(&vm->host_globals, sk_string(text));
    return entry ? sk_host_push(vm, entry->value) : SNAKELET_NAME_ERROR;
}

snakelet_status snakelet_set_global(snakelet_vm *vm, const char *name, size_t index)
{
    const sk_value *value = sk_at(vm, index);
    sk_host_request request;
    if (!name || !value)
        return SNAKELET_VALUE_ERROR;
    request.action = SK_HOST_GLOBAL;
    request.value = *value;
    request.bytes = name;
    request.count = strlen(name);
    return sk_host_protect(vm, &request, NULL);
}

snakelet_status snakelet_get_key(snakelet_vm *vm, size_t table, size_t key)
{
    sk_value object;
    const sk_value *index = sk_at(vm, key);
    snakelet_status status = sk_typed_at(vm, table, SK_VALUE_TABLE, &object);
    sk_host_request request;
    if (status != SNAKELET_OK)
        return status;
    if (!index)
        return SNAKELET_VALUE_ERROR;
    request.action = SK_HOST_GET_KEY;
    request.table = object.as.table;
    request.key = *index;
    return sk_host_protect(vm, &request, NULL);
}

snakelet_status snakelet_set_key(snakelet_vm *vm, size_t table, size_t key, size_t value)
{
    sk_value object;
    const sk_value *index = sk_at(vm, key);
    const sk_value *entry = sk_at(vm, value);
    snakelet_status status = sk_typed_at(vm, table, SK_VALUE_TABLE, &object);
    sk_host_request request;
    if (status != SNAKELET_OK)
        return status;
    if (!index || !entry)
        return SNAKELET_VALUE_ERROR;
    request.action = SK_HOST_SET_KEY;
    request.table = object.as.table;
    request.key = *index;
    request.value = *entry;
    return sk_host_protect(vm, &request, NULL);
}

snakelet_status snakelet_retain(snakelet_vm *vm, size_t index, snakelet_ref **reference)
{
    const sk_value *value = sk_at(vm, index);
    snakelet_ref *retained;
    if (!reference)
        return SNAKELET_VALUE_ERROR;
    *reference = NULL;
    if (!value)
        return SNAKELET_VALUE_ERROR;
    retained = (snakelet_ref *)vm->allocate(vm->alloc_context, NULL, 0, sizeof(*retained));
    if (!retained)
        return SNAKELET_OUT_OF_MEMORY;
    retained->value = *value;
    retained->next = vm->references;
    vm->references = retained;
    *reference = retained;
    return SNAKELET_OK;
}

snakelet_status snakelet_push_ref(snakelet_vm *vm, const snakelet_ref *reference)
{
    snakelet_ref *item;
    for (item = vm->references; item; item = item->next) {
        if (item == reference)
            return sk_host_push(vm, item->value);
    }
    return SNAKELET_VALUE_ERROR;
}

void snakelet_release(snakelet_vm *vm, snakelet_ref *reference)
{
    snakelet_ref **link = &vm->references;
    while (*link && *link != reference)
        link = &(*link)->next;
    if (*link) {
        *link = reference->next;
        vm->allocate(vm->alloc_context, reference, sizeof(*reference), 0);
    }
}

snakelet_status snakelet_run(const char *source, size_t length,
                             snakelet_write_fn write, void *context,
                             snakelet_error *error)
{
    snakelet_vm *vm = snakelet_open(write, context);
    snakelet_status status;
    if (!vm) {
        if (error) {
            error->line = 0;
            error->message = "Out of memory";
            error->source[0] = '\0';
        }
        return SNAKELET_OUT_OF_MEMORY;
    }
    status = snakelet_eval(vm, source, length, error);
    snakelet_close(vm);
    return status;
}

#undef SK_MAX_DEPTH
#undef SK_MAX_ARGUMENTS
#undef SK_MAX_INTEGER
#endif
