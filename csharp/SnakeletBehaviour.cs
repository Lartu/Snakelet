using UnityEngine;
using UnityEngine.SceneManagement;

namespace Snakelet
{
    /// <summary>Runs a trusted Snakelet TextAsset on Unity's main thread.</summary>
    public sealed class SnakeletBehaviour : MonoBehaviour
    {
        [SerializeField] private TextAsset script = null;
        [SerializeField] private TextAsset[] packages = new TextAsset[0];
        private ScriptInstance active;
        // Remember failed attempts too, so a broken asset is tried once per change.
        private TextAsset attemptedAsset;
        private bool started, reloading, destroyed, listeningForSceneChanges;
        private int callbackDepth;

#if UNITY_EDITOR
        private string attemptedSource;
        private bool checkSource;
#endif

        private sealed class ScriptInstance
        {
            internal readonly Vm Vm;
            internal readonly UnityBindings Bindings;
            internal readonly string Name;
            internal object Start, Update, FixedUpdate, LateUpdate, SceneChange;

            internal ScriptInstance(Vm vm, string name)
            {
                Vm = vm;
                Bindings = new UnityBindings(vm);
                Name = name;
            }

            internal object FindCallback(string name)
            {
                object callback;
                if (!Vm.TryGetGlobal(name, out callback)) return null;
                if (!Vm.IsFunction(callback))
                    throw new ScriptException(ErrorKind.TypeError, name + " must be a function");
                return callback;
            }
        }

        private void Awake() { CheckForScriptChange(); }

        private void OnEnable()
        {
            RefreshSceneSubscription();
#if UNITY_EDITOR
            checkSource = true;
            SnakeletAssetPostprocessor.AssetsChanged += CheckSourceOnNextUpdate;
#endif
        }

        private void OnDisable()
        {
            RefreshSceneSubscription();
#if UNITY_EDITOR
            SnakeletAssetPostprocessor.AssetsChanged -= CheckSourceOnNextUpdate;
#endif
        }

#if UNITY_EDITOR
        private void CheckSourceOnNextUpdate() { checkSource = true; }
#endif

        private void Start()
        {
            CheckForScriptChange();
            started = true;
            if (active != null) Invoke(active.Start);
            RefreshSceneSubscription();
        }

        /// <summary>Reevaluates the assigned TextAsset in a fresh VM during Play Mode.</summary>
        public bool ReloadScript() { return ReloadScript(script); }

        /// <summary>Stops the current script, then loads the replacement if one is supplied.</summary>
        public bool ReloadScript(TextAsset replacement)
        {
            if (!Application.isPlaying || destroyed || reloading || callbackDepth != 0)
                return false;
            script = replacement;
            return LoadScript(replacement, replacement == null ? null : replacement.text);
        }

        private void CheckForScriptChange()
        {
            if (reloading || destroyed || callbackDepth != 0) return;
            var requested = script == null ? null : script;
            if (!ReferenceEquals(requested, attemptedAsset))
            {
                LoadScript(requested, requested == null ? null : requested.text);
                return;
            }
#if UNITY_EDITOR
            if (!checkSource) return;
            checkSource = false;
            if (requested != null)
            {
                string source = requested.text;
                if (source != attemptedSource) LoadScript(requested, source);
            }
#endif
        }

        private bool LoadScript(TextAsset asset, string source)
        {
            attemptedAsset = asset == null ? null : asset;
#if UNITY_EDITOR
            attemptedSource = source;
            checkSource = false;
#endif
            ScriptInstance candidate = null;
            reloading = true;
            string name = asset == null ? null : asset.name;
            try
            {
                ReleaseScript();
                if (asset != null)
                {
                    candidate = new ScriptInstance(new Vm(message => Debug.Log(message, this)), name);
                    candidate.Vm.ModuleLoader = LoadPackage;
                    candidate.Vm.SetGlobal("self", new HostHandle(gameObject));
                    candidate.Vm.SetGlobal("transform", new HostHandle(transform));
                    candidate.Vm.Evaluate(source, name);
                    candidate.Start = candidate.FindCallback("start");
                    candidate.Update = candidate.FindCallback("update");
                    candidate.FixedUpdate = candidate.FindCallback("fixed_update");
                    candidate.LateUpdate = candidate.FindCallback("late_update");
                    candidate.SceneChange = candidate.FindCallback("on_scene_change");
                    if (started && candidate.Start != null) candidate.Vm.Call(candidate.Start);
                }
                if (destroyed) return false;
                active = candidate;
                candidate = null;
                RefreshSceneSubscription();
                return true;
            }
            catch (ScriptException error)
            {
                Report(error, name);
                return false;
            }
            finally
            {
                if (candidate != null) candidate.Bindings.Dispose();
                reloading = false;
            }
        }

        private string LoadPackage(string name)
        {
            if (packages == null) return null;
            TextAsset match = null;
            foreach (var asset in packages)
            {
                if (asset == null || asset.name != name) continue;
                if (match != null)
                    throw new System.InvalidOperationException("More than one package has this asset name");
                match = asset;
            }
            return match == null ? null : match.text;
        }

        private void Update()
        {
            CheckForScriptChange();
            if (active != null && active.Update != null) Invoke(active.Update, Time.deltaTime);
        }

        private void FixedUpdate()
        {
            if (active != null && active.FixedUpdate != null) Invoke(active.FixedUpdate, Time.fixedDeltaTime);
        }

        private void LateUpdate()
        {
            if (active != null && active.LateUpdate != null) Invoke(active.LateUpdate, Time.deltaTime);
        }

        private void RefreshSceneSubscription()
        {
            bool listen = isActiveAndEnabled && active != null && active.SceneChange != null;
            if (listen == listeningForSceneChanges) return;
            if (listen) SceneManager.activeSceneChanged += OnActiveSceneChanged;
            else SceneManager.activeSceneChanged -= OnActiveSceneChanged;
            listeningForSceneChanges = listen;
        }

        private void OnActiveSceneChanged(Scene previous, Scene current)
        {
            if (listeningForSceneChanges && isActiveAndEnabled && !reloading && active != null)
                Invoke(active.SceneChange, new HostHandle(previous), new HostHandle(current));
        }

        private void Invoke(object callback, params object[] args)
        {
            if (reloading || active == null || callback == null) return;
            ScriptInstance instance = active;
            ++callbackDepth;
            try { instance.Vm.Call(callback, args); }
            catch (ScriptException error)
            {
                Report(error, instance.Name);
                ReleaseScript();
            }
            finally { --callbackDepth; }
        }

        private void Report(ScriptException error, string name)
        {
            Debug.LogError(string.Format("{0}:{1}: {2}: {3}", error.ScriptName ?? name,
                                         error.Line, error.Kind, error.Message), this);
        }

        private void ReleaseScript()
        {
            var previous = active;
            active = null;
            RefreshSceneSubscription();
            if (previous != null) previous.Bindings.Dispose();
        }

        private void OnDestroy()
        {
            destroyed = true;
            ReleaseScript();
        }
    }

#if UNITY_EDITOR
    internal sealed class SnakeletAssetPostprocessor : UnityEditor.AssetPostprocessor
    {
        internal static event System.Action AssetsChanged;

        private static void OnPostprocessAllAssets(string[] imported, string[] deleted, string[] moved,
                                                   string[] movedFrom)
        {
            AssetsChanged?.Invoke();
        }
    }
#endif
}
