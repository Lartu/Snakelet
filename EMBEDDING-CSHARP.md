# Embed Snakelet in C# and Unity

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
callback you provide to `new Vm(...)`.

Set `vm.ModuleLoader` to a `Func<string, string>` to support
`using name`. The callback receives the module name and returns its
source, or `null` if it can’t find it. Snakelet runs the source in its own
global scope and caches the exported table. See [Using modules](LANGUAGE-REFERENCE.md#using-modules).

## Call in both directions

Provide a `Vm.NativeFunction` delegate to expose a C# function. It receives
the VM and an array of arguments. Return a supported value, or `null` for
`None`. Call a script function through `vm.Call(function, arguments...)`.

Group host functions in a named table. For example, the Unity bridge
exposes `unity.get()` and the command-line runner exposes `snek.accept()`.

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

## Try it in Unity

For scripts that call Unity APIs directly, see the [Unity API bridge](UNITY.md).
The example below shows how to expose your own functions one at a time.

1. Copy [Snakelet.cs](csharp/Snakelet.cs) and
   [SnakeletSpriteDemo.cs](csharp/SnakeletSpriteDemo.cs) into `Assets`.
2. Add the **Snakelet Sprite Demo** component to a sprite or another
   GameObject in your scene.
3. Enter Play Mode. The object moves right at two world units per second.
4. To try your own script, place it in an `Assets` `.txt` file and drag the
   resulting TextAsset to the component’s **Script** field.

The component loads the script at startup, keeps its `update` function,
and calls it with `Time.deltaTime` each frame. The script calls the bound
`set_x(sprite, x)` function to move a Unity `Transform`. Script errors go
to the Unity Console with their source locations.

The same component can run this script from a TextAsset.

```text
local x = start_x

def update(dt):
    x = x + 2 * dt
    set_x(sprite, x)
```
