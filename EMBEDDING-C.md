# Embed Snakelet in C

Copy [snakelet.h](snakelet.h) into your project. In one C file, put the
implementation macro before the include.

```c
#define SNAKELET_IMPLEMENTATION
#include "snakelet.h"
```

Other files can include `snakelet.h` for the declarations. Use a C89
compiler for the implementation. A C++ host can include the header and
link the C object. On systems with a separate math library, link `-lm`.

Try the [small command-line host](examples/run-snakelet.c) from this folder.

```sh
mkdir -p dont-commit
cc -std=c89 -pedantic-errors examples/run-snakelet.c -lm -o dont-commit/run-snakelet
./dont-commit/run-snakelet examples/table-keys.txt
```

For a persistent command-line prompt, build `snek.c` instead. It embeds the
same header. `snakelet_eval_interactive` keeps top-level locals across
entries and prints expression results other than `None`. Use ordinary
evaluation for script files.

## Run a script

`snakelet_run` takes source bytes and a length. It creates a temporary VM
and closes it when the script finishes. Give it a write callback for
`print`. A callback can receive several pieces of one line. Return zero
for success. The bytes are borrowed for that call and may contain NUL
bytes. Use the supplied length. Calling `print` without an output
callback raises a script `RuntimeError`.

When you want to keep globals and functions across frames, call
`snakelet_open(write, context)` once. It returns `NULL` on allocation
failure. Use `snakelet_eval_named(vm, name, source, length, &error)` to
load and run source. The VM copies both the name and source. The name
shows up in `error.source`, even if the error comes from a script function
called later. `snakelet_eval` does the same thing with an unnamed script.
Separate evaluations share script globals. Locals go out of scope at
the end of each ordinary evaluation unless a function captured them.
The evaluation APIs discard a top-level return value. Use
`snakelet_call` to get a function’s result.
Call `snakelet_close(vm)` when you’re done.

## Pass values and call functions

Each stack window starts at index `0`. `snakelet_top` reports its current
size. `snakelet_push_*` adds a value, and `snakelet_pop` removes values
from the top. `snakelet_push_copy` duplicates a stack value. The value
readers check the type at an index. A table or function copied on the
stack still refers to the same object. `snakelet_push_string` copies
the input bytes. `snakelet_string_at` gives you borrowed bytes and a
length. Use the length and keep the string on the stack or retained
until you’re done with those bytes.

| Task | API |
| --- | --- |
| Expose a value under a script name | Push it, use `snakelet_set_global`, then pop it |
| Read a script global | `snakelet_get_global` pushes its value |
| Make a table | `snakelet_push_table` |
| Read a table entry | Push a key and pass the table and key indices to `snakelet_get_key` |
| Write a table entry | Pass the table, key, and value indices to `snakelet_set_key` |
| Call a script function | Push its value, then its arguments, then call `snakelet_call` with the argument count |
| Keep a value between calls | `snakelet_retain`, then `snakelet_push_ref` when needed and `snakelet_release` when finished |

The setters leave their arguments on the stack. `snakelet_get_key` pushes
a result on success. A missing key gives `SNAKELET_KEY_ERROR`. An existing
entry holding `None` is a successful read. A successful `snakelet_call`
replaces the function and its arguments with one result. On failure, it
preserves the stack entries. Changes the script made before it failed
still take effect.

A native function is a `snakelet_native_fn`. It takes the VM and the context
pointer you provide to `snakelet_push_native`. Its arguments are the
initial values in its stack window. Leave those in place and either push
one result or return without a result to give the script `None`. Return
`SNAKELET_OK` for success or an error status for failure. Push a string
before returning an error status to supply the script’s error message.

Group host functions in a named table. Build it with
`snakelet_push_table`, store native functions with `snakelet_set_key`,
and expose the finished table with `snakelet_set_global`. For example,
the runner makes console input available as `snek.accept()`.

To support `using name`, call `snakelet_set_module_loader(vm, loader,
context)`. The loader receives the VM, the module name as a
NUL-terminated string, and your context. Push one source string with
`snakelet_push_string` and return `SNAKELET_OK`. If the module is
unavailable, return `SNAKELET_RUNTIME_ERROR` with an optional message
string. Snakelet manages execution, isolation, and caching.
Set the loader before evaluating scripts that use it. Each invocation
starts with an empty stack window. Copy the name if your host needs it
after the callback returns. Switching the loader affects future loads.
Previously imported modules stay cached in that VM.

The [moving sprite example](examples/moving-sprite.c) binds a native draw
function, retains a closure after loading the script, and invokes it
three times. The script gets a host-owned pointer through
`snakelet_push_handle`. The host is responsible for keeping the object
alive and validating that it can still be used.

```sh
mkdir -p dont-commit
cc -std=c89 -pedantic-errors examples/moving-sprite.c -lm -o dont-commit/moving-sprite
./dont-commit/moving-sprite
```

## Errors and memory

Check every status against `SNAKELET_OK`. `snakelet_error` provides a
message, a script name when supplied, and a one-based line. A zero line
means there’s no source location. Keep the error struct alive while
reading its message. Native calls that return a script error can be caught
with `except`. Allocation failures return directly to the host.

The VM collects unreachable script objects at execution boundaries. Values
on the stack and values retained through `snakelet_retain` stay alive.
Call `snakelet_collect(vm)` to collect between frames or while loading a
level. If the host needs a memory budget, use `snakelet_open_with_allocator`.
It supplies old and new sizes to a realloc-style callback. A new size of
zero frees the block, and a failed resize must leave the old block intact.
The allocator context must outlive the VM. Use one thread at a time per VM.
