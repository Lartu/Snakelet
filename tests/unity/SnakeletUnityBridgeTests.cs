using System.Collections;
using System.Reflection;
using NUnit.Framework;
using Snakelet;
using UnityEngine;
using UnityEngine.Events;
using UnityEngine.SceneManagement;
using UnityEngine.TestTools;

public sealed class SnakeletBridgeEvents
{
    public event System.Action<int> Changed;
    public void Raise(int count) { if (Changed != null) Changed(count); }
}

public sealed class SnakeletUnityBridgeTests
{
    private static void SetInspectorScript(SnakeletBehaviour behaviour, TextAsset asset)
    {
        typeof(SnakeletBehaviour).GetField("script", BindingFlags.Instance | BindingFlags.NonPublic)
            .SetValue(behaviour, asset);
    }

#if UNITY_EDITOR
    [UnityTest]
    public IEnumerator ReloadsAnEditedTextAssetInPlace()
    {
        string path = "Assets/snakelet-reload-" + System.Guid.NewGuid().ToString("N") + ".txt";
        var player = new GameObject();
        var behaviour = player.AddComponent<SnakeletBehaviour>();
        try
        {
            System.IO.File.WriteAllText(path, "unity.set(self, 'name', 'before import')\n");
            UnityEditor.AssetDatabase.ImportAsset(path, UnityEditor.ImportAssetOptions.ForceSynchronousImport);
            var asset = UnityEditor.AssetDatabase.LoadAssetAtPath<TextAsset>(path);
            Assert.IsTrue(behaviour.ReloadScript(asset));
            Assert.AreEqual("before import", player.name);

            System.IO.File.WriteAllText(path, "unity.set(self, 'name', 'after import')\n");
            UnityEditor.AssetDatabase.ImportAsset(path, UnityEditor.ImportAssetOptions.ForceSynchronousImport);
            for (int i = 0; i < 20 && player.name != "after import"; ++i) yield return null;
            Assert.AreEqual("after import", player.name);
        }
        finally
        {
            Object.Destroy(player);
            UnityEditor.AssetDatabase.DeleteAsset(path);
        }
    }
#endif

    [UnityTest]
    public IEnumerator FailedReloadStopsBothScriptsAndCanRecover()
    {
        var originalScene = SceneManager.GetActiveScene();
        var reloadScene = SceneManager.CreateScene("Snakelet reload test");
        var player = new GameObject();
        var behaviour = player.AddComponent<SnakeletBehaviour>();
        const string sceneManager = "local scenes = unity.type('UnityEngine.SceneManagement.SceneManager')\n";
        var first = new TextAsset(sceneManager + "saved = True\n" +
            "def update(dt):\n    unity.set(self, 'name', 'first update')\n" +
            "def changed(previous, current):\n    unity.set(self, 'name', 'old listener ran')\n" +
            "unity.listen(scenes, 'activeSceneChanged', changed)\n");
        var second = new TextAsset("try:\n    print(saved)\nexcept NameError:\n" +
            "    unity.set(self, 'name', 'fresh VM')\n" +
            "def start():\n    unity.set(transform, 'position', unity.new('Vector3', 7, 0, 0))\n");
        var invalid = new TextAsset(sceneManager +
            "def changed(previous, current):\n    unity.set(self, 'name', 'failed listener ran')\n" +
            "def update(dt):\n    unity.set(self, 'name', 'failed update')\n" +
            "def start():\n" +
            "    unity.call(scenes, 'SetActiveScene', unity.call(scenes, 'GetSceneByName', 'Snakelet reload test'))\n" +
            "    unity.listen(scenes, 'activeSceneChanged', changed)\n" +
            "    raise 'replacement failed'\n") { name = "broken" };
        try
        {
            yield return null;
            Assert.IsTrue(behaviour.ReloadScript(first));
            yield return null;
            yield return null;
            Assert.AreEqual("first update", player.name);

            LogAssert.Expect(LogType.Error, "broken:9: RuntimeError: replacement failed");
            SetInspectorScript(behaviour, invalid);
            player.name = "waiting";
            yield return null;
            yield return null;
            Assert.AreEqual(reloadScene, SceneManager.GetActiveScene());
            Assert.AreEqual("waiting", player.name);
            Assert.IsTrue(SceneManager.SetActiveScene(originalScene));
            Assert.AreEqual("waiting", player.name);
            Assert.IsTrue(behaviour.enabled);

            SetInspectorScript(behaviour, second);
            yield return null;
            yield return null;
            Assert.AreEqual("fresh VM", player.name);
            Assert.AreEqual(7, player.transform.position.x);

            player.transform.position = Vector3.zero;
            Assert.IsTrue(behaviour.ReloadScript());
            Assert.AreEqual(7, player.transform.position.x);
            Assert.IsTrue(behaviour.ReloadScript(null));
            Assert.IsTrue(behaviour.ReloadScript(first));
            yield return null;
            yield return null;
            Assert.AreEqual("first update", player.name);
            SetInspectorScript(behaviour, null);
            yield return null;
            yield return null;
            player.name = "unloaded";
            yield return null;
            yield return null;
            Assert.AreEqual("unloaded", player.name);
        }
        finally
        {
            Object.Destroy(player);
            Object.Destroy(first);
            Object.Destroy(second);
            Object.Destroy(invalid);
            SceneManager.SetActiveScene(originalScene);
            SceneManager.UnloadSceneAsync(reloadScene);
        }
    }

    [UnityTest]
    public IEnumerator SceneHookReceivesBothScenesAndFollowsTheActiveScript()
    {
        var original = SceneManager.GetActiveScene();
        var first = SceneManager.CreateScene("Snakelet first scene");
        var second = SceneManager.CreateScene("Snakelet second scene");
        var player = new GameObject("scene watcher");
        var behaviour = player.AddComponent<SnakeletBehaviour>();
        var script = new TextAsset("def on_scene_change(previous, current):\n" +
            "    unity.set(self, 'name', unity.get(previous, 'name'))\n" +
            "    unity.set(self, 'tag', 'Player')\n" +
            "    print(unity.get(current, 'name'))\n");
        var replacement = new TextAsset("def on_scene_change(previous, current):\n" +
            "    unity.set(self, 'name', unity.get(current, 'name'))\n");
        try
        {
            yield return null;
            Assert.IsTrue(behaviour.ReloadScript(script));
            Assert.IsTrue(SceneManager.SetActiveScene(first));
            Assert.AreEqual(original.name, player.name);
            Assert.AreEqual("Player", player.tag);

            behaviour.enabled = false;
            player.name = "paused";
            Assert.IsTrue(SceneManager.SetActiveScene(second));
            Assert.AreEqual("paused", player.name);
            behaviour.enabled = true;
            Assert.IsTrue(behaviour.ReloadScript(replacement));
            Assert.IsTrue(SceneManager.SetActiveScene(first));
            Assert.AreEqual(first.name, player.name);

            Assert.IsTrue(behaviour.ReloadScript(null));
            Assert.IsTrue(SceneManager.SetActiveScene(second));
            Assert.AreEqual(first.name, player.name);
        }
        finally
        {
            Object.Destroy(player);
            Object.Destroy(script);
            Object.Destroy(replacement);
            SceneManager.SetActiveScene(original);
            SceneManager.UnloadSceneAsync(first);
            SceneManager.UnloadSceneAsync(second);
        }
    }

    [UnityTest]
    public IEnumerator ScriptMovesAnObjectAcrossFrames()
    {
        var asset = Resources.Load<TextAsset>("unity-move");
        Assert.IsNotNull(asset, "Put examples/unity-move.txt in an Assets/Resources folder.");
        var player = new GameObject();
        player.transform.position = new Vector3(3, 8, 0);
        player.SetActive(false);
        var behaviour = player.AddComponent<SnakeletBehaviour>();
        SetInspectorScript(behaviour, asset);
        try
        {
            player.SetActive(true);
            for (int i = 0; i < 8; ++i) yield return null;
            Assert.IsTrue(behaviour.enabled);
            Assert.AreEqual("Snakelet player", player.name);
            Assert.Greater(player.transform.position.x, 3);
            Assert.AreEqual(8, player.transform.position.y);
        }
        finally
        {
            Object.Destroy(player);
        }
    }

    [Test]
    public void CallsUnityMethodsAndConvertsValues()
    {
        var vm = new Vm();
        var gameObject = new GameObject("bridge test");
        try
        {
            using (new UnityBindings(vm))
            {
                vm.SetGlobal("go", new HostHandle(gameObject));
                vm.Evaluate("local Vector3 = unity.type('Vector3')\n" +
                    "local position = unity.new(Vector3, 2, 3, 4)\n" +
                    "unity.set(position, 'x', 7)\n" +
                    "local tr = unity.get(go, 'transform')\n" +
                    "unity.set(tr, 'position', position)\n" +
                    "generic_x = unity.get(unity.generic(go, 'GetComponent', ['Transform']), 'position')\n" +
                    "mask = unity.call(unity.type('LayerMask'), 'GetMask', 'Default')\n" +
                    "local hit = unity.ref(None)\n" +
                    "local ray = unity.new('Ray', unity.new(Vector3, 0, 2, 0), unity.get(Vector3, 'down'))\n" +
                    "local plane = unity.new('Plane', unity.get(Vector3, 'up'), 0)\n" +
                    "hits = unity.call(plane, 'Raycast', ray, hit)\n" +
                    "distance = unity.value(hit)\n" +
                    "local hit_kind = unity.type('HideFlags')\n" +
                    "unity.set(go, 'hideFlags', unity.get(hit_kind, 'HideInHierarchy'))\n" +
                    "local result = unity.call(go, 'GetComponents', unity.type('Transform'))\n" +
                    "components = unity.count(result)\n" +
                    "component_name = unity.get(unity.at(result, 0), 'name')\n" +
                    "rounding = unity.call(unity.type('Mathf'), 'Max', unity.cast('int', 3), unity.cast('int', 4))\n",
                    "bridge operations");
                Assert.AreEqual(new Vector3(7, 3, 4), gameObject.transform.position);
                Assert.AreEqual(gameObject.transform.position, ((HostHandle)vm.GetGlobal("generic_x")).Value);
                Assert.AreEqual(1d, vm.GetGlobal("mask"));
                Assert.AreEqual(true, vm.GetGlobal("hits"));
                Assert.AreEqual(2d, vm.GetGlobal("distance"));
                Assert.AreEqual(HideFlags.HideInHierarchy, gameObject.hideFlags);
                Assert.AreEqual(1d, vm.GetGlobal("components"));
                Assert.AreEqual("bridge test", vm.GetGlobal("component_name"));
                Assert.AreEqual(4d, vm.GetGlobal("rounding"));
                var error = Assert.Throws<ScriptException>(() => vm.Evaluate("unity.call(go, 'NoSuchMethod')\n", "invalid"));
                Assert.AreEqual(ErrorKind.NameError, error.Kind);
                Assert.AreEqual("invalid", error.ScriptName);
                Assert.AreEqual(1, error.Line);
            }
        }
        finally { Object.DestroyImmediate(gameObject); }
    }

    [Test]
    public void ReleasesEventSubscriptionsAndDisablesCallbacks()
    {
        var vm = new Vm();
        var events = new SnakeletBridgeEvents();
        var signal = new UnityEvent();
        vm.SetGlobal("events", new HostHandle(events));
        vm.SetGlobal("signal", new HostHandle(signal));
        using (new UnityBindings(vm))
        {
            vm.Evaluate("sum = 0\n" +
                "def changed(n):\n" +
                "    sum = sum + n\n" +
                "def activated():\n" +
                "    sum = sum + 10\n" +
                "subscription = unity.listen(events, 'Changed', changed)\n" +
                "unity.call(signal, 'AddListener', activated)\n");
            events.Raise(2);
            signal.Invoke();
            Assert.AreEqual(12d, vm.GetGlobal("sum"));
            vm.Evaluate("unity.unlisten(subscription)\n");
            events.Raise(2);
            Assert.AreEqual(12d, vm.GetGlobal("sum"));
            vm.Evaluate("unity.call(signal, 'RemoveListener', activated)\n");
            signal.Invoke();
            Assert.AreEqual(12d, vm.GetGlobal("sum"));
            vm.Evaluate("unity.call(signal, 'AddListener', activated)\n");
            vm.Evaluate("subscription = unity.listen(events, 'Changed', changed)\n");
        }
        events.Raise(2);
        signal.Invoke();
        Assert.AreEqual(12d, vm.GetGlobal("sum"));
    }
}
