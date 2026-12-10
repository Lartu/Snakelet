# Use the Unity API from Snakelet

[UnityBindings.cs](csharp/UnityBindings.cs) gives Snakelet access to public
managed APIs exposed by the Unity modules and packages loaded in your game.
It looks up types and members at runtime, so you can use GameObjects,
components, physics, audio, animation, scene management, and other installed
modules through the same interface.

## Move your first GameObject

1. Copy [Snakelet.cs](csharp/Snakelet.cs), [UnityBindings.cs](csharp/UnityBindings.cs),
   and [SnakeletBehaviour.cs](csharp/SnakeletBehaviour.cs) into `Assets`.
2. Copy [unity-move.txt](examples/unity-move.txt) into `Assets` too. Add the
   **Snakelet Behaviour** component to a GameObject and assign the text asset
   to its **Script** field.
3. Enter Play Mode. The object moves right at two world units per second.

The component provides `self` for the GameObject and `transform` for its
Transform. It runs the script once during `Awake`. It calls `start()` in
`Start`, and passes elapsed seconds to `update(dt)`, `fixed_update(dt)`,
and `late_update(dt)` if the script defines them.

### Load script packages

Add your package TextAssets to the component’s **Packages** list. For
example, assign an asset named `enemies.txt` that defines a global table
called `enemies`. Add `using enemies` to your main script, then call
`enemies.spawn()` if the package provides it. The name is case-sensitive
and comes from the TextAsset’s name in Unity, without the file extension.

Packages load when first used and stay cached for the life of that VM.
Reload the main script to pick up changes to a package that is already
loaded. Each **Snakelet Behaviour** has its own VM and package cache.
See [Using modules](LANGUAGE-REFERENCE.md#using-modules) for package code.

### Swap scripts during Play Mode

Change the component’s **Script** field in the Inspector. The new asset
loads on the next `Update`. In the Editor, changes to the same asset also
reload once Unity imports the edited text. When the component is disabled,
it checks for changes on the first `Update` after it is enabled again.

From C# on Unity’s main thread, call `behaviour.ReloadScript(newAsset)` to
swap immediately or `behaviour.ReloadScript()` to rerun the assigned asset.
Both return `true` on success. Pass `null` or clear the **Script** field to
stop the current script.

Reload stops the current VM and releases its event subscriptions before
running the replacement in a fresh VM. Top-level code runs first, then
`start()` runs once for the new script. If loading or `start()` fails,
the replacement VM is released too. The component stays idle until a
later reload, and the Unity Console reports the error. Changes the
replacement already made to Unity objects still take effect.

### React to an active scene change

Define `on_scene_change(previous, current)` to receive the old and new Unity
Scene handles while the component is enabled.

```text
def on_scene_change(previous, current):
    print("Active scene: ", unity.get(current, "name"))
```

An additive scene load triggers this hook when it changes the active
scene. To receive changes across scene loads that would destroy your
GameObject, keep the object alive with `DontDestroyOnLoad`. [Unity’s active scene event](https://docs.unity3d.com/2022.3/Documentation/ScriptReference/SceneManagement.SceneManager-activeSceneChanged.html)

### Use the bridge from your own C# code

Create `new UnityBindings(vm)` before evaluating a script. Use the same VM
on Unity's main thread, and dispose the bridge when you are done. A bridge
can expose project types too. Pass their assemblies explicitly, for example
`new UnityBindings(vm, "unity", typeof(PlayerInventory).Assembly)`.
Use this bridge with scripts you trust. The script gets the authority of the
Unity methods and objects you give it.

## The `unity` table

| Call | What it does |
| --- | --- |
| `unity.type("Vector3")` | Finds a type. Use its full name for types outside `UnityEngine`, such as `UnityEngine.SceneManagement.SceneManager`. |
| `unity.new(type, ...)` | Calls a public constructor. The type can also be a name. |
| `unity.get(target, "name")` | Reads a public property or field. A type handle selects a static member. |
| `unity.set(target, "name", value)` | Writes a property or field and returns the target. |
| `unity.call(target, "Method", ...)` | Calls a public instance or static method. |
| `unity.generic(target, "Method", [type, ...], ...)` | Calls a generic method with explicit type arguments. |
| `unity.at(collection, key)` / `unity.put(collection, key, value)` | Reads or writes a one-dimensional array or a collection with an `Item` indexer. |
| `unity.count(collection)` | Gets the length or count of a collection. |
| `unity.alive(value)` | Checks whether a value is present. Destroyed Unity objects count as absent. |
| `unity.cast("float", number)` | Gives a value an explicit parameter type to select an overload. Also accepts names such as `int`, `string`, and full Unity type names. |
| `unity.ref(value)` / `unity.value(reference)` | Makes a holder for a `ref` or `out` argument and reads the value after the call. Use `unity.ref(None)` for `out`. |
| `unity.listen(target, "Event", callback)` | Subscribes a Snakelet function to a public C# event and returns a subscription. |
| `unity.unlisten(subscription)` | Removes the subscription. |

Unity objects, vectors, and enums cross the bridge as handles. To update a
field on a struct returned by a property, keep the struct, edit it, and
assign it back. [The movement example](examples/unity-move.txt) does this
with `Transform.position`. Choose an array overload by passing a zero-based
Snakelet table where the method expects a one-dimensional array. Use
`unity.get(unity.type("ForceMode2D"), "Impulse")` for an enum member, or
pass `"Impulse"` when the parameter type is known.

This adds a Rigidbody2D and applies an impulse to it.

```text
local body = unity.generic(self, "AddComponent", ["Rigidbody2D"])
local impulse = unity.new("Vector2", 0, 5)
local mode = unity.get(unity.type("ForceMode2D"), "Impulse")
unity.call(body, "AddForce", impulse, mode)
```

For a UnityEvent, get the event object and call `AddListener` or
`RemoveListener` with the same Snakelet function. The bridge removes its
managed subscriptions and UnityEvent listeners when it is disposed. Other
methods that accept callbacks can retain them according to Unity's API.
Callbacks created by a disposed bridge stop invoking the script.

## Editor and player builds

Available APIs depend on the Unity version, installed packages, and target
platform. The bridge covers public managed signatures usable through
reflection. Editor-only APIs such as `UnityEditor.AssetDatabase`, Unity
message overrides defined dynamically in a script, pointers, ref-like types
such as `Span<T>`, ref returns, and arbitrary delegate signatures are outside
this bridge. Script callbacks can bind to void delegates with zero to four
ordinary arguments. Use a small C# binding for APIs that need other shapes.

The Play Mode tests cover movement, hot reload, active scene changes,
reflection calls, value types, generic methods, `out` values, and both
subscription forms. For players with managed
stripping, preserve the methods a script will call with `link.xml` or
`[Preserve]`. For IL2CPP, test the player on the intended target. Generic
methods and callback adapters invoked only through reflection can need
explicit AOT references or direct C# wrappers. [Unity’s stripping guide](https://docs.unity.cn/Manual/managed-code-stripping.html) · [Unity’s AOT restrictions](https://docs.unity.cn/Manual/ScriptingRestrictions.html)

To rerun the Play Mode checks, put
[SnakeletUnityBridgeTests.cs](tests/unity/SnakeletUnityBridgeTests.cs) and the
three source files from the setup section into a Play Mode test assembly in
a scratch Unity project with the Unity Test Framework. Put `unity-move.txt`
under `Assets/Resources`. Run
`SnakeletUnityBridgeTests` from the Test Runner’s **PlayMode** tab.
