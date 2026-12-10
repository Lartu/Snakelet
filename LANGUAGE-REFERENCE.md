# The Snakelet language

Snakelet is a small scripting language for programs that want to run a bit
of code of their own. The program running a script is its **host**. The
host decides what the script can do, such as draw a sprite or change a
player’s score. The same language runs in the C and C# implementations.

- [First steps](#first-steps)
- [Values and names](#values-and-names)
- [Expressions](#expressions)
- [Tables](#tables)
- [Decisions and loops](#decisions-and-loops)
- [Functions](#functions)
- [Using modules](#using-modules)
- [Handling errors](#handling-errors)
- [Built-in functions](#built-in-functions)

## First steps

```text
local name = "Little dino"
print("Hello, ", name)
```

A script runs from top to bottom. Write one statement per line. A `#`
starts a comment outside a quoted string. Blank lines and lines with only
comments can appear anywhere. A line break ends a statement, including
inside parentheses and square brackets.

Indent the body after `:` with spaces. A tab in the leading whitespace
is a syntax error. Each new block can use any greater number of spaces.
Lines in the same block must have the same indentation, and a dedent must
match an earlier level. Four spaces per level is a good convention.

## Values and names

| Value | Examples |
| --- | --- |
| Empty value | `None` or `none` |
| Boolean | `True`, `False`, `true`, `false` |
| Number | `0`, `25`, `3.5`, `-4` |
| String | `"Hello"`, `'你好'` |
| Table | `[]`, `[10, 20]` |
| Function | A name defined with `def` or a native function supplied by the host |
| Host handle | An opaque value supplied by the host, such as a sprite |

A number is a double-precision floating-point value. Write digits before
and after a decimal point. A minus sign negates a number. A string can use
single or double quotes. Write `\n` for a line break, `\r` for a carriage
return, `\t` for a tab, and `\\` for a backslash. `\'` and `\"` put quotes
inside a string.

Names start with an ASCII letter or `_`, then may also contain digits.
`score` and `Score` are different names. Keywords and literal spellings
are reserved.

```text
score = 10
if True:
    local score = 99
    print(score)  # 99
print(score)      # 10
```

`local name = expression` makes a new binding for the rest of the current
block. The right side is evaluated before the new name is available.
`name = expression` changes the nearest visible local with that name, or
writes a global when there’s no local. Reading an undefined name raises
`NameError`. Globals belong to the VM, so a host can run another script
in the same VM and still see them.

## Expressions

Parentheses group expressions. The following table goes from tightest to
loosest binding.

| Forms | Meaning |
| --- | --- |
| `f(x)`, `t[key]`, `t.field` | Call, index, field access |
| `-x` | Numeric negation |
| `*`, `/`, `%` | Multiply, divide, remainder |
| `+`, `-` | Addition and subtraction. `+` also joins two strings |
| `==`, `!=`, `<`, `<=`, `>`, `>=`, `in`, `not in` | Compare or check a table key |
| `not` | Invert truthiness and return a boolean |
| `and` | Return the left value if false, otherwise evaluate and return the right |
| `or` | Return the left value if true, otherwise evaluate and return the right |

Binary operators of equal precedence group left to right. Join comparisons
with `and`, as in `x > 0 and x < 10`. Both `and` and `or` can skip their
right side entirely. Only `False` and `None` count as false. The number
`0`, empty strings, and empty tables count as true.

Equality compares strings, numbers, and booleans by value. Tables and
script functions compare by identity. Values of different types compare
unequal. Use `"Hello, " + name` to join two strings. Adding a string and
a number raises `TypeError`. Ordering and other arithmetic take numbers.
Division and remainder by zero raise `ZeroDivisionError`. A nonzero
remainder has the divisor’s sign, so `-3 % 2` is `1`. Snakelet reports a
`ValueError` when a numeric
operation produces a non-finite result.

## Tables

A table is a dictionary. Square brackets can give it initial entries with
keys starting at `0`. `["coin", "gem"]` creates keys `0` and `1`.

```text
local inventory = ["coin"]
inventory[8] = "gem"
inventory.quest = None
print(len(inventory))           # 3
print("quest" in inventory)     # True
del inventory["quest"]
print("quest" not in inventory) # True
print(inventory[8])              # gem
```

Use strings or whole numbers from `-9007199254740991` through
`9007199254740991` as keys. Negative numbers are ordinary keys.
`t.field` means `t["field"]`. `in` and `not in` check keys. Reading or
deleting a missing key raises `KeyError`. Assigning `None` keeps the key.
`len(t)` counts all keys, and `del` leaves the other keys as they were.

When you assign a table to another name, both names see changes to the
same entries. Passing a table to a function shares it the same way.

## Decisions and loops

```text
local lives = 2
if lives > 0:
    print("Ready!")
else:
    print("Game over")

while lives > 0:
    print(lives)
    lives = lives - 1

for local i in range(0, 3):
    print(i)  # 0, then 1, then 2

for i in range(3, 0, -1):
    print(i)  # 3, then 2, then 1
```

`if` runs its block when its condition is true. `else` is optional.
`while` tests before each iteration. `for local i` creates a new local
binding for each iteration. `for i` writes to the global `i`, which
remains available after the loop. If the loop runs zero times, it makes
no assignment. A local with the same name still shadows the global
when you read that name.

`range(start, stop)` counts up by one. With `range(start, stop, step)`,
use a positive step to count up or a negative step to count down.
The loop stops before it reaches or passes `stop`. The bounds and step
are evaluated once, in order, and must be whole numbers in the same
range as integer keys. A zero step raises `ValueError`.

## Functions

```text
def make_counter(start):
    local count = start
    def step(amount):
        count = count + amount
        return count
    return step

local score = make_counter(0)
print(score(10), " ", score(5))  # 10 15
```

`def name(parameters):` creates a function. A file-level definition uses
normal assignment rules. A nested definition declares a local function
and can call itself. Functions capture the local bindings they can see
when defined. Those bindings stay alive if the function escapes, and
later assignments to a captured binding are visible to the function.

Arguments are positional, comma-separated, and evaluated left to right.
Calls can appear inside expressions and can use a function stored in a
table or returned by another call. Each parameter gets its own local
binding. Assigning a different value to it leaves the caller’s binding
alone.

Give a trailing parameter a default with `name = expression`. Put all
required parameters first. A call can omit any trailing arguments that
have defaults. Passing `None` explicitly uses `None`.

```text
def greet(name, greeting = "Hello"):
    return greeting + ", " + name

print(greet("Dino"))          # Hello, Dino
print(greet("Dino", "Hey"))   # Hey, Dino
```

Defaults are evaluated left to right each time the `def` runs, in the
surrounding scope. If a default creates a table, calls that omit that
argument share the table. Too few or too many arguments raise `TypeError`.

`return expression` returns one value. A bare `return` or reaching the
end of the function gives back `None`. At the top level, `return` ends
the script. The current host evaluation APIs discard that top-level value.

## Using modules

`using name` asks the host for the source of a module. In `snek`,
`using enemies` loads `enemies.sn` from the main script’s directory.

```text
# enemies.sn
enemies = []
count = 0

def spawn():
    count = count + 1
    return count

enemies.spawn = spawn
```

```text
# main.sn
using enemies
print(enemies.spawn())  # 1
```

A module runs in its own global scope. It must define a global table with
the same name as the module. Only that table is added to the caller’s
global scope. Functions in the table can still read and change the
module’s private state. Built-ins and globals registered by the host
are available inside modules.

A successful import runs once per VM. Later imports of the same name
share its table. Missing modules, circular imports, and a missing or
invalid export table raise `RuntimeError`.

## Handling errors

```text
local settings = []
try:
    print(settings["volume"])
except KeyError as message:
    print("Using the default volume.")
finally:
    print("Settings checked.")
```

`try` takes one or more `except` blocks, a `finally` block, or both. The
first handler matching the error kind runs. A bare `except:` catches any
script error and goes last. `as name` binds the message string for that
handler. `finally` runs when the protected body or handler leaves,
including on return and when an error propagates. A return or error from
`finally` takes the place of a pending return or error.

| Catchable kind | Example cause |
| --- | --- |
| `KeyError` | Reading or deleting an absent key |
| `TypeError` | Calling a number or adding a string to a number |
| `NameError` | Reading an undefined name. The message names it, for example `Undefined name 'score'` |
| `ValueError` | Using a fractional range bound |
| `ZeroDivisionError` | Dividing by zero |
| `RuntimeError` | `raise "message"` or a runtime failure reported by the host |

Use `raise "message"` to raise a `RuntimeError`. A bare `raise` inside a
handler passes that error on. Syntax errors and out-of-memory failures go
straight to the host. An uncaught error also goes to the host, with its
kind, message, and source line when available.

## Built-in functions

- `print(value, ...)` writes values directly next to each other and ends
  the line. Include a space yourself where you want one, as in
  `print("Score: ", score)`. Calling `print()` writes a blank line.
  The function returns `None`, and the host supplies the output destination.
- `len(value)` counts keys in a table or Unicode code points in a string.
  `len("你好")` is `2`, and `len("🦕")` is `1`. A letter followed by a
  separate combining accent counts as two code points.
- `substr(text, start)` returns the text from the zero-based `start`
  position to the end. `substr(text, start, length)` takes up to `length`
  code points instead. Both bounds must be whole numbers from `0` through
  `9007199254740991`. A start at or past the end returns `""`.
  For example, `substr("🦕egg", 1, 2)` returns `"eg"`.
- `find(text, needle)` returns the first match as a zero-based code point
  position, or `None` if there’s no match. Pass a third argument to start
  at a later position. The start must be a non-negative whole number.
  `find("🦕save.txt", ".")` returns `5`.
  An empty needle matches at the starting position, up to the end of the string.
- `split(text, separator)` returns a table of strings at keys `0`, `1`,
  and so on. The separator is literal and must be nonempty. Adjacent
  separators and separators at either end leave empty strings in the table.
  Pass a third argument, `maxsplit`, to limit how many times to split.
  For example, `split("a,b,c", ",", 1)` gives `["a", "b,c"]`.
  The limit must be a whole number. Use `0` to keep the whole string in
  one entry, or `-1` to split at every separator as usual.
- `join(parts, separator)` puts the separator between strings.
  `join(["coin", "gem"], ", ")` gives `"coin, gem"`. The table must have
  consecutive numeric keys starting at `0`. Gaps or extra keys raise
  `KeyError`, and non-string values raise `TypeError`. An empty table gives
  `""`.
- `replace(text, old, new)` replaces every non-overlapping match of `old`
  with `new`. Use `""` as the replacement to remove matches. An empty
  `old` inserts `new` before, between, and after the code points in the
  string. On empty text it inserts `new` once.
- `trim(text)` removes leading and trailing Unicode whitespace, including
  spaces, tabs, and line breaks. It keeps whitespace inside the string.
  For example, `trim("  little dino\n")` returns `"little dino"`.
- `keys(table)` returns a new table whose values are the original keys,
  stored at indices `0` through `len(table) - 1`. Keys with `None` values
  still appear. The order is unspecified. Later edits to the original table
  leave this snapshot as it was.
- `str(value)` turns a value into text. Try `"Score: " + str(42)`.
  Strings stay as they are. Numbers use `.` as the decimal point.
  Tables, functions, and host handles display as `<table>`, `<function>`,
  and `<handle>`.
- `number(value)` leaves a number as it is or reads a number from a
  string. For example, `number(" -1.5e2 ")` is `-150`. The string can
  have surrounding whitespace, a sign, a decimal point, and an exponent.
  Invalid numeric text raises `ValueError`. Other value types raise
  `TypeError`.
- `type(value)` returns one of the strings `"none"`, `"boolean"`,
  `"number"`, `"string"`, `"table"`, `"function"`, or `"handle"`.

Call these math functions by name, as in `floor(player.x)`.

| Function | Result |
| --- | --- |
| `min(a, b, ...)` | The smallest of two or more numbers |
| `max(a, b, ...)` | The largest of two or more numbers |
| `abs(x)` | The magnitude of `x` |
| `floor(x)` | The greatest integer at or below `x`. For example, `floor(-1.5)` is `-2` |
| `ceil(x)` | The smallest integer at or above `x`. For example, `ceil(-1.5)` is `-1` |
| `sqrt(x)` | The square root of `x`. Negative inputs raise `ValueError` |
| `sin(angle)`, `cos(angle)` | Sine and cosine of an angle in radians |
| `atan2(y, x)` | The angle in radians from the positive x-axis to the vector `(x, y)`. Returns `0` when both arguments are zero |

These functions raise `TypeError` if you pass the wrong number of arguments
or pass a value that isn’t a number.

The first version supports up to 32 function parameters and call
arguments, 64 nested calls, and 63 nested indentation levels. The C and
C# runtimes keep private execution formats. Host integration is covered
in the [C guide](EMBEDDING-C.md) and the [C# guide](EMBEDDING-CSHARP.md).
