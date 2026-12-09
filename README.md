![](images/snakelet_logo.png)

# Snakelet

Snakelet is a little scripting language you can put inside a C program or a
Unity game. It uses Python-style indentation, explicit `local` variables,
and tables that work like dictionaries.

## Try Snakelet in your terminal

```sh
cc -std=c89 -pedantic-errors snek.c -lm -o snek
./snek
```

Try `2 + 2` at the prompt. Enter a blank line to finish a block and press
Ctrl+D on macOS or Linux to exit. To run a file, use
`./snek examples/table-keys.txt`.

- Start with the [language reference](LANGUAGE-REFERENCE.md) or try the
  [table keys example](examples/table-keys.txt).
- Use the [C guide](EMBEDDING-C.md) to embed the single C89 header.
- Use the [C# and Unity guide](EMBEDDING-CSHARP.md) to import the managed
  interpreter and move a sprite with a script.
- Use the [Unity API bridge](UNITY.md) to call Unity methods and control
  GameObjects directly from Snakelet.
- See [Snakelet’s design notes](SNAKELET.md) for how the runtime works.
