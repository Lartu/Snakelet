# The MiniDino language

## Give something a name

```text
LET coins BE 0
SET coins TO coins + 1

IF coins = 1 THEN
    PRINT "I found a coin!"
ELSE
    PRINT "Coins so far", coins
END IF
```

`LET` gives a value a name. `SET` changes a name you already have or an
entry in a table. `PRINT` writes a line. When you give it more than one
value, separate them with commas and it will put a space between them.

A file runs from top to bottom. A line break ends a statement unless
you’re still inside parentheses. Indentation is there to help you read.
Anything after `#` outside a string is a comment. Names use ASCII letters,
digits, underscores, and hyphens. Start with a letter or underscore.
A hyphen between two letters belongs to the name, as in `move-right`.
Use spaces for subtraction. Keywords and names are case-insensitive.
Keywords are reserved as names.

## Values

| Value | Example |
| --- | --- |
| Number | `42`, `0.5` |
| Text | `"Hello, 你好!"` |
| Boolean | `TRUE`, `FALSE` |
| Missing value | `NIL` |
| Table | `player`, after declaring it with `TABLE` |
| Sub-procedure | `move-right`, after declaring it with `SUB` |

Whole numbers and decimals use the same double-precision number type.
Write a digit on each side of the decimal point. Text uses UTF-8. Inside
double quotes, use `\n` for a new line, `\t` for a tab, `\r` for a carriage
return, `\"` for a double quote, and `\\` for a backslash.

## Tables

```text
TABLE player
    x IS 40
    y IS 24
END TABLE

TABLE rooms
    title IS "A Small Adventure"
    ITEM "Meadow"
    ITEM "Cave"
END TABLE

SET player:x TO player:x + 4
PRINT rooms:0          # Meadow
PRINT rooms:title      # A Small Adventure
LET room-number BE 1
PRINT rooms:(room-number)  # Cave
```

`TABLE` makes a new table and gives it a local name. Its entries are
filled from top to bottom before that name comes into scope. `ITEM`
assigns keys `0`, `1`, and so on. Named entries leave that counter alone.
Use `TABLE name` followed by `END TABLE` to start with an empty table.

Read `player:x` as “the x in player.” A bare name after `:` is a literal
field name. A number after `:` is a numeric key. Use `:(expression)` to
look up a key you have in a variable or need to calculate. Lookups can
chain, as in `coins:0:x`. Keys can be finite numbers or text. The key
`0` is a number and `"0"` is text. Named fields are folded to lowercase,
so `player:X` and `player:("x")` find the same entry. Text keys you pass
directly keep their case.

An absent key gives `NIL`. Setting an entry to `NIL` removes that entry
and leaves all the other keys where they were. `size(table)` counts the
entries that are present, including named fields. In a list with no named
fields and keys packed from `0`, `SET list:(size(list)) TO value` adds an
item at the end. If you’ve left holes in the list, pick the key explicitly.

`LET other-player BE player` shares the same table. Changes you make
through either name show up through both. A new `TABLE` makes a fresh one.
You can put tables and sub-procedures inside other tables.

## Decisions and loops

```text
IF player:x > 100 THEN
    PRINT "You made it!"
END IF

FOR EACH room-name AT key IN rooms DO
    PRINT key, room-name
REPEAT
```

`IF` takes a boolean. Use `ELSE` for the other branch. `WHILE condition DO`
checks the condition each time through. `FOR EACH value IN table DO`
visits every entry. Add `AT key` if you need its key as well. Both loops
end with `REPEAT`. `BREAK` leaves the innermost loop in the current
sub-procedure or file.

`FOR EACH` makes its loop names local to each iteration. The order is
unspecified. Use `WHILE` with a counter starting at `0` when you want to
visit a packed list in order. You can change the values in the table as
you go. Adding or removing keys in the table being visited is an error.

## Functions

```text
SUB make-coin WITH x, y
    TABLE coin
        x IS x
        y IS y
        taken IS FALSE
    END TABLE
    RETURN coin
END SUB

SUB twice WITH number
    RETURN number * 2
END SUB

LET coin BE make-coin(twice(36), 20 + 4)
PRINT coin:x, coin:y  # 72 24
```

`RETURN expression` gives back one value and leaves the function. The
value can be any MiniDino value, including a table or another function.
A bare `RETURN` or reaching `END SUB` gives back `NIL`. Every `SUB` follows
the same rules. A file can also return a value to its host.

Use `move-right(player, 0.5)` inside an expression. Calls can be nested,
used in arithmetic or comparisons, and followed by table lookups, as in
`make-coin(72, 24):x`. Use `CALL move-right WITH player, 0.5` to run the
same function and discard its result. Commas between arguments are
mandatory in both forms, as they are between parameters. Pass one argument
per parameter. With no arguments, write `draw()` or `CALL draw`. Omit
`WITH` from a declaration with no parameters.

### What happens to the arguments

Numbers, text, booleans, and `NIL` are passed by value. A parameter has its
own local name, so assigning to it leaves the caller’s variable alone.
Tables and functions are passed by reference to the same object. Changing
an entry in a table through a parameter changes the caller’s table too.
Assigning a different table to the parameter changes only that local name.
A passed function keeps the same captured variables.

```text
TABLE player
    x IS 24
END TABLE
LET step BE 8

SUB move WITH target, distance
    SET target:x TO target:x + distance
    SET distance TO 0
    RETURN target:x
END SUB

LET new-x BE move(player, step)
PRINT new-x, player:x, step  # 32 32 8
```

### Which names a function can see

Each `LET`, `TABLE`, and `SUB` declares a local for the rest of
its block. Names can be reused in an inner block. Each loop trip gets its
own locals. `SET` changes the nearest declaration. A misspelled name is
an error. Sub-procedures can call themselves. They keep the variables
visible at their declaration alive and see later changes to those variables.
A host can supply names such as `size` or `game`. You can declare a local
with the same name or change entries in a supplied table. The host’s
name itself can only be changed by the host.

## Expressions

| From tightest to loosest | Forms |
| --- | --- |
| Lookups and calls | `table:key`, `table:(key)`, `roll()` |
| Negating a number | `-` |
| Multiplication, division, remainder | `*`, `/`, `MODULO` |
| Addition and subtraction | `+`, `-` |
| Joining text | `JOIN` |
| Comparing | `=`, `<>`, `<`, `>`, `<=`, `>=` |
| Negating a boolean | `NOT` |
| Combining conditions | `AND`, then `OR` |

Parentheses group expressions. At the same precedence, binary operators
group left to right. Use `AND` between two comparisons instead of
chaining them. `AND` and `OR` skip the right side when the left side
already gives the answer. Calls and table entries evaluate left to right.
`SET table:(key) TO value` evaluates the destination once, before the
value.

Arithmetic takes numbers. Division and modulo by zero report an error.
`MODULO` gives a remainder with the sign of the left operand. `JOIN`
takes two pieces of text. Use `text(value)` to convert a number,
boolean, or `NIL` to text. `=` and `<>` compare by value for numbers,
text, and booleans and by identity for tables and functions. Values
of different types are unequal. Ordering compares two numbers or two
pieces of text. Text sorts in UTF-8 byte order.

Using a value of the wrong type stops the current script or callback
and reports the source line. An absent table entry is ordinary `NIL`,
so `IF player:target <> NIL THEN` checks for a target. `IS` introduces a
named table entry, as in `x IS 40`.

## Where a game fits

[Collect the coins](examples/collect-coins.dino) returns a table with
`update` and `draw` sub-procedures. A future host can call `update` with
the elapsed time in seconds and call `draw` to paint the next frame.
It can offer a `game` table with `key-down` for checking a key, `clear`
for filling the screen, and `rectangle` for drawing from a top-left
corner. The example fits a 256 × 144 window at its starting positions.

The design gives a future runtime one number type and one collection
type. Dense numeric keys can use an array while other keys use a hash
table. The availability and meaning of an entry stay the same either
way. A bytecode format and the choice of game library can wait.
