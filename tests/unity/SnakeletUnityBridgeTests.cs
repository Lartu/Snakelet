using System.Collections;
using System.Reflection;
using NUnit.Framework;
using Snakelet;
using UnityEngine;
using UnityEngine.Events;
using UnityEngine.TestTools;

public sealed class SnakeletBridgeEvents
{
    public event System.Action<int> Changed;
    public void Raise(int count) { if (Changed != null) Changed(count); }
}

public sealed class SnakeletUnityBridgeTests
{
    [UnityTest]
    public IEnumerator ScriptMovesAnObjectAcrossFrames()
    {
        var asset = Resources.Load<TextAsset>("unity-move");
        Assert.IsNotNull(asset, "Put examples/unity-move.txt in an Assets/Resources folder.");
        var player = new GameObject();
        player.transform.position = new Vector3(3, 8, 0);
        player.SetActive(false);
        var behaviour = player.AddComponent<SnakeletBehaviour>();
        typeof(SnakeletBehaviour).GetField("script", BindingFlags.Instance | BindingFlags.NonPublic)
            .SetValue(behaviour, asset);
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
