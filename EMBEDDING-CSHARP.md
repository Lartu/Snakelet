# Embed Snakelet in C#

Add [Snakelet.cs](csharp/Snakelet.cs) to your C# project. It contains the
managed interpreter and uses standard library types. A native plug-in is
unnecessary.

```csharp
using Snakelet;

var vm = new Vm(System.Console.Write);
vm.Evaluate("print('Hello from Snakelet')\n", "hello");
```

`Vm.Evaluate` parses and runs source. The optional name is included in
script errors. A VM keeps its own globals. `SetGlobal` adds or replaces a
value and `GetGlobal` reads it. A script uses `print` through the output
callback you provide to `new Vm(...)`. An omitted callback makes
`print` raise `RuntimeError`.

Separate calls to `Evaluate` share globals, and each call begins with
fresh locals. If you need a result in C#, define a function, get it
with `GetGlobal`, and invoke it with `Call`. `Evaluate` discards
top-level return values.

Set `vm.ModuleLoader` to a `Func<string, string>` to support
`using name`. The callback receives the module name and returns its
source, or `null` if it can’t find it. Snakelet runs the source in its own
global scope and caches the exported table. Switching the loader
affects future loads. Previously imported modules stay cached in that
VM. See [Using modules](LANGUAGE-REFERENCE.md#using-modules).

## Call in both directions

Provide a `Vm.NativeFunction` delegate to expose a C# function. It receives
the VM and an array of arguments. Return a supported value, or `null` for
`None`. Call a script function through `vm.Call(function, arguments...)`.

Group host functions in a named table. For example, the command-line
runner exposes `snek.accept()` and the example below exposes
`game.announce()`.

```csharp
using Snakelet;

var vm = new Vm(System.Console.Write);
var player = new Table();
player["score"] = 0;
vm.SetGlobal("player", player);
var game = new Table();
game["announce"] = new Vm.NativeFunction((machine, values) =>
{
    System.Console.WriteLine("Score is now " + values[0]);
    return null;
});
vm.SetGlobal("game", game);
vm.Evaluate(
    "def add_coin():\n" +
    "    player.score = player.score + 1\n" +
    "    game.announce(player.score)\n" +
    "    return player.score\n", "score");

object addCoin = vm.GetGlobal("add_coin");
double score = (double)vm.Call(addCoin);
```

## Share values and handle errors

| Snakelet value | C# value |
| --- | --- |
| `None` | `null` |
| Boolean | `bool` |
| Number | `double`. Common integer types and `float` convert when passed in |
| String | `string` |
| Table | `Snakelet.Table` |
| Script function | An `object` to pass to `vm.Call` |
| Host function | `Vm.NativeFunction` |
| Host-owned object | `new HostHandle(object)` |

A table is shared across the host and script. Use `table[key]` to read or
write it. `table.Contains(key)` and `TryGet` distinguish an absent key
from an entry holding `null`. Keeping a reference to a function keeps its
captured locals alive. Let go of callbacks, tables, and the VM when a
level closes so the managed garbage collector can reclaim them. Keep
functions with their owning VM and use one thread at a time per VM.

Catch `ScriptException` around `Evaluate` and `Call`. It reports `Kind`,
`Message`, `ScriptName`, and `Line`. A native function can throw a
`ScriptException` with a script error kind. Ordinary C# exceptions from a
native callback become `RuntimeError`. Out-of-memory failures go back to
the C# host. The host should check that objects in `HostHandle` are still
valid before using them.
