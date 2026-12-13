![](images/snakelet_logo.png)

# Snakelet

Snakelet is a little scripting language you can put inside a C or C#
program. It uses Python-style indentation, explicit `local` variables, and
tables that work like dictionaries.

## Try Snakelet in your terminal

Use `dont-commit/` for local builds and scratch files. Git ignores
that folder.

```sh
mkdir -p dont-commit
cc -std=c89 -pedantic-errors snek.c -lm -o dont-commit/snek
./dont-commit/snek
```

Try `2 + 2` at the prompt. Enter a blank line to finish a block and press
Ctrl+D on macOS or Linux to exit. To run a file, use
`./dont-commit/snek examples/table-keys.txt`.

`./dont-commit/snek -v` shows the version and build timestamp. Arguments after
the script filename go to the script as strings via `snek.sys_args()`.

### Use the `snek` table

The command-line runner provides its console, file, and system functions
in the `snek` table. `snek.accept()` reads one line of text from standard
input. Pass a prompt to show it before reading.

```text
local name = snek.accept("What's your name? ")
if name != None:
    print("Hello, " + name + "!")
```

The returned line has no line ending. A blank line gives `""`, and an
end-of-file before any input gives `None`. To read everything through
end-of-file, use `snek.accept("", True)`. This keeps the line breaks and
returns `""` if there’s no input left.

To pipe input to a script, run it by filename, as in
`./dont-commit/snek script.snek < input.txt`. Use `./dont-commit/snek -`
to read the script itself from standard input.

| Function | Result |
| --- | --- |
| `snek.file_read(path)` | Read the file into a string. |
| `snek.file_write(path, text)` | Create a file or replace its contents. |
| `snek.file_append(path, text)` | Add to a file, creating it if needed. |
| `snek.file_exists(path)` | Check whether a file or directory exists. |
| `snek.file_list(path)` | Return a zero-indexed table of entry names in filesystem order. |
| `snek.file_mkdir(path)` | Create one directory. Its parent must already exist. |
| `snek.file_rename(old, new)` | Rename or move a file or directory. |
| `snek.file_remove(path)` | Remove a file or an empty directory. |
| `snek.path_join(first, second, ...)` | Join components with the platform’s separator. An absolute component starts a new path. |
| `snek.sys_cwd()` | Return the absolute working directory. |
| `snek.sys_location()` | Return the absolute directory of the script, or `None` in the REPL or when running from standard input. |
| `snek.sys_args()` | Return the arguments after the script filename as a zero-indexed table. |
| `snek.sys_env(name)` | Return an environment variable’s value, or `None` if it’s unset. |
| `snek.sys_exit(code = 0)` | Exit the runner immediately with a whole-number status from 0 to 255. |

Relative paths start from the working directory. To find files next to
the script, use its location.

```text
local config = snek.path_join(snek.sys_location(), "assets", "config.txt")
local settings = snek.file_read(config)
```

A failed file operation raises `RuntimeError`. The message gives the
operation, path, and operating system error. Write, append, mkdir,
rename, and remove return `None` on success. Write and append use the
supplied bytes as-is, so include any line breaks you want. A failed
write can leave a partially written file. `path_join` joins path text
without checking the filesystem or resolving `..`.

`snek.sys_exit()` defaults to status 0. It stops execution immediately,
including any pending `finally` blocks.

Use `using enemies` to load `enemies.sn` from the main script’s directory.
In the REPL or with `snek -`, modules are found in the working directory.
See [Using modules](LANGUAGE-REFERENCE.md#using-modules) for an example.

- Open the [Snakelet documentation](docs/index.html) in a browser for a
  searchable reference, writing guide, and host setup.
- Start with the [language reference](LANGUAGE-REFERENCE.md) or try the
  [table keys example](examples/table-keys.txt).
- Use the [C guide](EMBEDDING-C.md) to embed the single C89 header.
- Use the [C# guide](EMBEDDING-CSHARP.md) to embed the managed interpreter
  and call functions between C# and Snakelet.
- See [Snakelet’s design notes](SNAKELET.md) for how the runtime works.
