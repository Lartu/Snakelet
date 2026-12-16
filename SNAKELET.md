# Snakelet

Snakelet is a small embedded scripting language. A script looks like
Python and its tables behave like dictionaries. Explicit `local`
declarations and Lua-style embedding keep the language small. The host
supplies the functions and objects the script can work with.

The [language reference](LANGUAGE-REFERENCE.md) covers the syntax and
runtime rules shared by the C and C# implementations. The
[C guide](EMBEDDING-C.md) and [C# guide](EMBEDDING-CSHARP.md)
show how to put Snakelet inside a program of your own.

## Run Snakelet in a terminal

From this folder, build the [command-line runner](snek.c).

```sh
mkdir -p dont-commit
cc -std=c89 -pedantic-errors snek.c -lm -o dont-commit/snek
./dont-commit/snek examples/table-keys.txt
```

Run `./dont-commit/snek` without a file for the interactive prompt. Globals, top-level
locals, and functions stay available while the prompt is open. Use a blank
line to submit a block. `./dont-commit/snek -` reads a script from standard input
without showing prompts. The runner embeds [snakelet.h](snakelet.h).

This build supports nested functions, locals, expressions, `if` / `else`,
`while`, counted and table loops, dictionaries, and `try` / `except` / `finally`.
It compiles source to in-memory bytecode and runs it on a stack VM. A
mark-and-sweep collector reclaims unreachable values during execution,
and `snakelet_run` frees the VM when it returns.

## The language to start with

```text
def even_numbers(limit):
    local numbers = []
    local index = 0
    for local i in range(0, limit):
        if i % 2 == 0:
            numbers[index] = i
            index = index + 1
    return numbers

local numbers = even_numbers(100)
print(numbers[0])             # 0
print(numbers[len(numbers) - 1])  # 98
```

- **Names and blocks.** Use indentation, `:` after a block header, and `#`
  for comments. Names are case-sensitive. `local` declares a name in the
  current block. Parameters are local to their function. Plain assignment
  updates the nearest local if there is one, otherwise it writes to the
  script’s global environment. Reading an unknown name is an error.
- **Values and expressions.** Start with `None`, booleans, numbers, strings,
  tables, and functions. The literals are `None`, `False`, and `True`.
  `none`, `false`, and `true` are aliases. Names are still case-sensitive.
  Use one number type, a `double`, and give `%` Python’s floor-remainder
  behavior. Join strings with `+` and count their Unicode code points with
  `len`. Use arithmetic, comparisons, key membership (`in`, `not in`),
  and short-circuiting `and`, `or`, and `not`. In a condition, `False`
  and `None` count as false.
  Every other value counts as true, including `0`.
- **Control flow.** Start with `if`, `else`, `while`, and
  `for i in range(start, stop)`. The loop counts up by one or takes a
  third argument to step by a different amount. A negative step counts
  down. The loop excludes `stop`. Use `for local i` to give each iteration
  its own binding, or `for i` to write to the global `i`.
  `for local key in table` visits the keys present when the loop starts,
  in unspecified order. Use `table[key]` to read the corresponding value.
  `while` checks its condition before each iteration.
  Use `noop` on its own line to fill an otherwise empty block.
- **Functions.** `def` defines a function. `return expression` returns one
  value, and reaching the end returns `None`. Calls work inside expressions
  and take commas between arguments. Trailing parameters can have defaults.
  Snakelet evaluates them when the definition runs, so an omitted argument
  can share a table with later calls to the same function. Function values
  can be returned and stored in tables, and functions can capture locals
  from an enclosing scope. Every parameter gets a local binding. Tables
  and functions keep their shared identity, so changing a table entry
  through a parameter is visible to the caller. Assigning a new value to
  the parameter is local.
  A nested `def` declares a local function in the enclosing block. It can
  call itself and still sees changes to captured variables after the outer
  function returns. Each execution of a `def` creates a new function value.

```text
def make_counter():
    local count = 0
    def step():
        count = count + 1
        return count
    return step

local step = make_counter()
while step() < 3:
    print("Still counting")
```

## One table type

Every table is a dictionary. `[]` makes an empty one, and `[10, 20]`
makes a dictionary with keys `0` and `1`. Integer keys are ordinary
keys. Use integers from `-9007199254740991` through `9007199254740991`,
including sparse keys.
Tables also accept string keys. `player.x` is another way to write
`player["x"]`.

```text
local player = []
player.x = 40
player.y = 24
player[0] = "idle"
```

Use `key in table` to check whether a key exists, or `key not in table`
to check whether it’s missing. Both test keys, including keys that hold
`None`. Reading a missing key, including
a missing field such as `player.x`, raises `KeyError`. Assigning
`None` stores it as a value, so the key still exists.

Use `del table[key]` to remove an entry. Deleting a missing key raises
`KeyError`. `len(table)` counts every present key, including string
keys and entries holding `None`. Deleting an entry leaves the other keys
where they are.

```text
local inventory = []
inventory[8] = "gem"
inventory["quest"] = None
print(len(inventory))          # 2
print("quest" in inventory)    # True
del inventory["quest"]
print("quest" not in inventory)  # True
print(len(inventory))          # 1
print(inventory[8])           # gem
```

Use `table[len(table)] = i` to append when the table has consecutive
numeric keys starting at zero. If it also has named entries or skipped
numbers, use an explicit counter for the keys you want to assign, as
in the even-number example.

## Handling errors

```text
def load_sprite(sprites, name):
    try:
        return sprites[name]
    except KeyError:
        return sprites["placeholder"]
    finally:
        print("Finished looking up ", name)
```

`except` and `finally` are optional. A `try` with neither discards any
catchable error and resumes after the block, like a bare `except` containing
only `noop`.
An `except KeyError:` handles that kind of error from the `try` body. You
can write more than one `except` block. The first matching one runs.
A bare `except:` catches any of the errors below and goes last. Write
`except KeyError as error:` to give the error message a local name
inside the handler.

`finally` runs when control leaves the `try` or its handler, including
when a function returns or a catchable error is still on its way out. Use it for
cleanup. If it finishes normally, the pending return or error continues.
A new error or return from `finally` takes its place.

| Error | When it happens |
| --- | --- |
| `SyntaxError` | You import a module with invalid syntax. |
| `KeyError` | You read or delete a table key that doesn’t exist. |
| `TypeError` | You use the wrong kind of value, such as calling a number. |
| `NameError` | You read a name that hasn’t been defined. |
| `ValueError` | A value has the right type but is invalid for the operation, such as the bound in `range(0, 2.5)`. |
| `ZeroDivisionError` | You divide by zero or use zero as the divisor in `%`. |
| `RuntimeError` | The script raises a message or a host callback reports a general failure. |

`raise "Could not load the level"` raises a `RuntimeError` with that
message. A bare `raise` inside an `except` block passes the current error
on. An uncaught error goes back to the host with its kind, message, and
source location. When using `snakelet_run`, the status gives the error kind
and the error struct holds the message and line. Syntax errors in the main
script stop it before it starts. Use `except SyntaxError:` to catch a
syntax error during an import. If the VM runs out of memory, it
aborts the current call and reports the failure to the host. The host
handles cleanup in that case.

## Embedding Snakelet

The host creates a VM, makes values available to a script, and loads
source from a memory buffer with a name for error messages. The host can register a C
function such as `draw_sprite`, and a script can give the host a function
such as `update(dt)` to call again next frame.

Use `snakelet_open` and `snakelet_eval` to keep a VM alive across calls.
`snakelet_eval` copies the source, so the host can release its buffer after
the call. Use `snakelet_eval_named` to put a script name in diagnostics,
including errors from functions called later. Use `snakelet_push_native`
and `snakelet_set_global` to expose a C function. Use `snakelet_get_global`
to push a script function, push its
arguments, then use `snakelet_call`. On success the function and arguments
are replaced with one result. If a call fails, its stack entries remain
available. Script changes made before the error still take effect.

- Use an opaque VM state and a small C stack API for passing arguments
  and results. Give every callback a host context pointer so a game can
  use its own state. In a native callback, arguments start at stack index
  `0`. Leave the arguments in place and push one value to return it.
  `snakelet_get_key` reports `SNAKELET_KEY_ERROR` for an absent key, so the
  host can tell it apart from `None`.
- Give the host explicit retain and release operations for values it
  needs across calls. A retained value keeps its table or function alive
  until released or the VM closes. The same mechanism roots a script
  callback between frames.
- Support host-owned handles for things like sprites. The first API can
  pass one through a script and back to its native functions. The host
  owns the object and can reject a handle that has expired.
- Return uncaught errors to the host as status values with their kind,
  message, and source line. Separate VM states have independent globals and
  memory. The host supplies the output callback used by `print` and any
  other access to the outside world.

The [moving sprite example](examples/moving-sprite.c) runs three headless
frames. C owns the sprite and retains the `update` callback. The script
keeps its position in a closure and calls back into C to draw.

```sh
mkdir -p dont-commit
cc -std=c89 -pedantic-errors examples/moving-sprite.c -lm -o dont-commit/moving-sprite
./dont-commit/moving-sprite
```

Use `snakelet_open_with_allocator` to supply an allocator and its context.
It receives the old and new byte sizes on every allocation, resize, and
free. A host can use those sizes to track a per-VM memory budget. The
allocator also owns the VM allocation itself. `snakelet_open` uses the C
standard library allocator.

## Who owns the memory?

**Snakelet owns script memory.** Numbers, booleans, and `None` fit directly
in a VM value. Strings, tables, functions that capture locals, and loaded
bytecode live in the VM’s heap. A tracing collector starts from values the
script or host can still reach, such as globals, active call frames, and
retained handles. It frees the objects it can no longer reach. This also
frees cycles, such as a table that stores itself, once nothing can reach it.
Closing the VM frees all its memory and invalidates its retained handles.

**The host keeps script values it needs between calls.** Values on the C
API stack stay alive while they’re on the stack. Retain an `update`
function if you’ll call it again next frame. Release that handle when the
level closes. Copy a string you need beyond the lifetime of its VM value.

**The host owns game resources.** A script can hold a sprite handle. The
game decides when the sprite is destroyed and checks that the handle is
still valid when a script uses it. Collecting the script handle leaves the
host resource’s lifetime to the host.

Snakelet uses a mark-and-sweep collector. It first marks the objects the VM
can reach, following references from each object to the next. Then it
sweeps the heap and frees the objects it didn’t mark. Collection runs at
statement and loop boundaries after allocations cross a threshold. A host
can also call `snakelet_collect(vm)` between frames or during a loading
screen. A full collection can take
longer than a frame, so measure pause times in the moving-sprite demo.
Incremental collection is the next step if those pauses show up in games.
The host can supply an allocator to enforce a memory budget. If a new
allocation exceeds that budget between collection points, the VM reports
an out-of-memory error to the host.

## C89 or C++11?

Use **C89 for the runtime and public header**. A C project can build it
from source without adding a C++ compiler or runtime, and a C++11 project
can include the same header with C linkage. The cost is more explicit
allocation and cleanup. Keep those in a few well-defined places in the
runtime. C++11 would make internal cleanup easier with RAII, and a C API
would still let C applications link to it, but building it from source
would still require the C++ toolchain. A thin C++ wrapper can come later.

## One file to embed

Ship the complete interpreter as a single **`snakelet.h`**. Include it
wherever you need the C API. In exactly one `.c` file, define
`SNAKELET_IMPLEMENTATION` before including it to compile the runtime.
That can be a C file the host already has.

```c
#define SNAKELET_IMPLEMENTATION
#include "snakelet.h"
```

The header contains the parser, VM, and C API. It builds as C89 with the
standard C library and needs no generated files or third-party libraries.
A C++ host includes the same header for declarations and links the C
object. Test both a C89 host and a C++11 host that links to the C runtime.

## How scripts run

The C runtime compiles source to private bytecode and frees the syntax
tree before execution. The C# runtime executes its parsed statement and
expression objects. Both hosts can load a script once and call its
functions every frame without parsing again.
Opcodes are private and can change as scripts reveal what needs to be
faster. Measure performance against Lua on comparable scripts once both
execute the same workload.

## First version

- [The C89 runtime](snakelet.h) runs the original script and can call
  script functions from C and C++ hosts. The moving sprite example shows
  how a C host can retain a script callback across frames.
- [The managed C# runtime](csharp/Snakelet.cs) runs the same scripts and
  lets a C# host provide functions, values, and module source.
- The [language reference](LANGUAGE-REFERENCE.md), [C embedding guide](EMBEDDING-C.md),
  and [C# embedding guide](EMBEDDING-CSHARP.md) include working examples.

Both runtimes support [modules](LANGUAGE-REFERENCE.md#using-modules)
through a loader supplied by the host.

The Lua stack and state are the reference for the shape of the native
API. [Lua 5.4 C API](https://www.lua.org/manual/5.4/manual.html#4)
