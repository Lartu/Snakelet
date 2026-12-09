using UnityEngine;

namespace Snakelet
{
    /// <summary>Runs a trusted Snakelet TextAsset on Unity's main thread.</summary>
    public sealed class SnakeletBehaviour : MonoBehaviour
    {
        [SerializeField] private TextAsset script = null;
        private Vm vm;
        private UnityBindings bindings;
        private object update, fixedUpdate, lateUpdate;
        private bool faulted;

        private void Awake()
        {
            if (script == null) return;
            vm = new Vm(message => Debug.Log(message, this));
            bindings = new UnityBindings(vm);
            vm.SetGlobal("self", new HostHandle(gameObject));
            vm.SetGlobal("transform", new HostHandle(transform));
            try
            {
                vm.Evaluate(script.text, script.name);
                update = FindCallback("update");
                fixedUpdate = FindCallback("fixed_update");
                lateUpdate = FindCallback("late_update");
            }
            catch (ScriptException error) { Report(error); }
        }

        private void Start()
        {
            if (vm == null || faulted) return;
            try { Invoke(FindCallback("start")); }
            catch (ScriptException error) { Report(error); }
        }

        private object FindCallback(string name)
        {
            object callback;
            if (!vm.TryGetGlobal(name, out callback)) return null;
            if (!vm.IsFunction(callback))
                throw new ScriptException(ErrorKind.TypeError, name + " must be a function");
            return callback;
        }

        private void Update() { Invoke(update, Time.deltaTime); }
        private void FixedUpdate() { Invoke(fixedUpdate, Time.fixedDeltaTime); }
        private void LateUpdate() { Invoke(lateUpdate, Time.deltaTime); }

        private void Invoke(object callback, params object[] args)
        {
            if (faulted || callback == null) return;
            try { vm.Call(callback, args); }
            catch (ScriptException error) { Report(error); }
        }

        private void Report(ScriptException error)
        {
            faulted = true;
            Debug.LogError(string.Format("{0}:{1}: {2}: {3}", error.ScriptName,
                                         error.Line, error.Kind, error.Message), this);
            if (bindings != null) bindings.Dispose();
            enabled = false;
        }

        private void OnDestroy()
        {
            if (bindings != null) bindings.Dispose();
            bindings = null;
            update = fixedUpdate = lateUpdate = null;
            vm = null;
        }
    }
}
