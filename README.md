# Snakelet

Snakelet is a little scripting language you can put inside a C program or a
Unity game. It uses Python-style indentation, explicit `local` variables,
and tables that work like dictionaries.

- Start with the [language reference](LANGUAGE-REFERENCE.md) or try the
  [original even-number script](snakelet.txt).
- Use the [C guide](EMBEDDING-C.md) to embed the single C89 header.
- Use the [C# and Unity guide](EMBEDDING-CSHARP.md) to import the managed
  interpreter and move a sprite with a script.
- Use the [Unity API bridge](UNITY.md) to call Unity methods and control
  GameObjects directly from Snakelet.
- See [Snakelet’s design notes](SNAKELET.md) for how the runtime works.

## The original MiniDino draft

MiniDino is a little language for making 2D games. If you can read
`SET player:x TO player:x + 4`, you already know how to move something.

```text
TABLE player
    x IS 40
    y IS 24
    speed IS 90
END TABLE

SUB move-right WITH player, seconds
    SET player:x TO player:x + player:speed * seconds
    RETURN player:x
END SUB

LET camera-x BE move-right(player, 0.5) - 16
PRINT player:x, camera-x  # 85 69
```

A player is a table. A row of coins is a table too. Give entries names
when you want to look them up by name, or write `ITEM` and MiniDino will
number them for you.

`move-right` changes the shared player table and returns the new position.
Use `CALL move-right WITH player, 0.5` when you only need to move the player.

- [The language](LANGUAGE.md) describes the first draft.
- [Collect the coins](examples/collect-coins.dino) shows what a little game
  could look like. The window, keyboard, and drawing come from a future host.
