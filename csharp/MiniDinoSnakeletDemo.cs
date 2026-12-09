using Snakelet;
using UnityEngine;

// Add this component to a sprite or any GameObject with a Transform.
public sealed class MiniDinoSnakeletDemo : MonoBehaviour
{
    [SerializeField] private TextAsset script = null;
    private Vm vm;
    private object update;

    private const string DefaultScript =
        "def make_update():\n" +
        "    local x = start_x\n" +
        "    def step(dt):\n" +
        "        x = x + 2 * dt\n" +
        "        set_x(sprite, x)\n" +
        "    return step\n" +
        "update = make_update()\n";

    private void Start()
    {
        vm = new Vm(message => Debug.Log(message, this));
        var target = transform;
        vm.SetGlobal("start_x", target.position.x);
        vm.SetGlobal("sprite", new HostHandle(target));
        vm.SetGlobal("set_x", new Vm.NativeFunction(SetX));
        try
        {
            vm.Evaluate(script == null ? DefaultScript : script.text,
                        script == null ? "moving-sprite" : script.name);
            update = vm.GetGlobal("update");
        }
        catch (ScriptException error) { Report(error); }
    }

    private void Update()
    {
        if (update == null) return;
        try { vm.Call(update, Time.deltaTime); }
        catch (ScriptException error) { Report(error); }
    }

    private void OnDestroy()
    {
        update = null;
        vm = null;
    }

    private static object SetX(Vm vm, object[] arguments)
    {
        if (arguments.Length != 2 || !(arguments[0] is HostHandle) || !(arguments[1] is double))
            throw new ScriptException(ErrorKind.TypeError, "set_x expects a sprite and an x coordinate");
        var target = ((HostHandle)arguments[0]).Value as Transform;
        if (target == null)
            throw new ScriptException(ErrorKind.ValueError, "The sprite no longer exists");
        var position = target.position;
        position.x = (float)(double)arguments[1];
        target.position = position;
        return null;
    }

    private void Report(ScriptException error)
    {
        Debug.LogError(string.Format("{0}:{1}: {2}: {3}", error.ScriptName,
                                    error.Line, error.Kind, error.Message), this);
        enabled = false;
    }
}
