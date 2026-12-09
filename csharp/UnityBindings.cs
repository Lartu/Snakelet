using System;
using System.Collections;
using System.Collections.Generic;
using System.Globalization;
using System.Reflection;
using UnityEngine.Scripting;
using UnityObject = UnityEngine.Object;

namespace Snakelet
{
    /// <summary>Bridges Snakelet values to the public managed Unity APIs loaded in this player.</summary>
    public sealed class UnityBindings : IDisposable
    {
        private const BindingFlags Public = BindingFlags.Public | BindingFlags.FlattenHierarchy;
        private const double MaxExactInteger = 9007199254740991.0;
        private readonly Vm vm;
        private readonly HashSet<Assembly> additionalAssemblies = new HashSet<Assembly>();
        private readonly Dictionary<string, Type> types = new Dictionary<string, Type>(StringComparer.Ordinal);
        private readonly Dictionary<Type, Dictionary<string, MemberInfo[]>> members =
            new Dictionary<Type, Dictionary<string, MemberInfo[]>>();
        private readonly List<Subscription> subscriptions = new List<Subscription>();
        private bool disposed;

        private sealed class TypeToken
        {
            internal readonly Type Type;
            internal TypeToken(Type type) { Type = type; }
        }

        private sealed class Reference
        {
            internal object Value;
        }

        private sealed class TypedValue
        {
            internal readonly Type Type;
            internal readonly object Value;
            internal TypedValue(Type type, object value) { Type = type; Value = value; }
        }

        private sealed class Subscription
        {
            internal Action Remove;
        }

        private sealed class UnityListener
        {
            internal object Target;
            internal object Function;
            internal Delegate Delegate;
            internal MethodInfo Remove;
        }

        private readonly List<UnityListener> unityListeners = new List<UnityListener>();

        public UnityBindings(Vm vm, string name = "unity", params Assembly[] projectAssemblies)
        {
            this.vm = vm ?? throw new ArgumentNullException(nameof(vm));
            if (projectAssemblies != null)
                foreach (Assembly assembly in projectAssemblies)
                    if (assembly != null) additionalAssemblies.Add(assembly);
            var api = new Table();
            Bind(api, "type", 1, a => new HostHandle(new TypeToken(ResolveType(Text(a[0])))));
            Bind(api, "new", 1, Construct);
            Bind(api, "get", 2, ReadMember);
            Bind(api, "set", 3, WriteMember);
            Bind(api, "call", 2, a => Call(a, false));
            Bind(api, "generic", 3, a => Call(a, true));
            Bind(api, "at", 2, a => Index(a, false));
            Bind(api, "put", 3, a => Index(a, true));
            Bind(api, "count", 1, Count);
            Bind(api, "alive", 1, a => !IsMissing(Unwrap(a[0])));
            Bind(api, "cast", 2, Cast);
            Bind(api, "ref", 1, a => new HostHandle(new Reference { Value = a[0] }));
            Bind(api, "value", 1, a => Wrap(Unwrap(RequireReference(a[0]).Value)));
            Bind(api, "listen", 3, Listen);
            Bind(api, "unlisten", 1, Unlisten);
            vm.SetGlobal(name, api);
        }

        private void Bind(Table api, string name, int minimum, Func<object[], object> operation)
        {
            int maximum = name == "new" || name == "call" || name == "generic" ? int.MaxValue : minimum;
            api[name] = new Vm.NativeFunction((_, args) =>
            {
                if (disposed) throw Error(ErrorKind.RuntimeError, "The Unity bridge is closed");
                if (args.Length < minimum || args.Length > maximum)
                    throw Error(ErrorKind.TypeError, "Wrong number of arguments to unity." + name);
                try { return operation(args); }
                catch (TargetInvocationException exception)
                {
                    var cause = exception.InnerException ?? exception;
                    if (cause is OutOfMemoryException || cause is ScriptException) throw cause;
                    throw Error(ErrorKind.RuntimeError, cause.Message);
                }
            });
        }

        private static ScriptException Error(ErrorKind kind, string message)
        {
            return new ScriptException(kind, message);
        }

        private static string Text(object value)
        {
            var text = value as string;
            if (text == null) throw Error(ErrorKind.TypeError, "Expected a name as text");
            return text;
        }

        private static bool IsMissing(object value)
        {
            return value == null || value is UnityObject && (UnityObject)value == null;
        }

        private static object Unwrap(object value)
        {
            var handle = value as HostHandle;
            var typed = (handle == null ? value : handle.Value) as TypedValue;
            return typed != null ? typed.Value : handle == null ? value : handle.Value;
        }

        private static object Wrap(object value)
        {
            if (IsMissing(value)) return null;
            if (value is string || value is bool || value is Table || value is Vm.NativeFunction)
                return value;
            if (value is Type) return new HostHandle(new TypeToken((Type)value));
            if (IsNumber(value.GetType()))
            {
                var number = Convert.ToDouble(value, CultureInfo.InvariantCulture);
                if (!double.IsNaN(number) && !double.IsInfinity(number) &&
                    (!(value is long || value is ulong || value is decimal) || Math.Abs(number) <= MaxExactInteger))
                    return number;
            }
            return new HostHandle(value);
        }

        private static Reference RequireReference(object value)
        {
            var reference = Unwrap(value) as Reference;
            if (reference == null) throw Error(ErrorKind.TypeError, "Expected a value from unity.ref");
            return reference;
        }

        private Type ResolveType(string name)
        {
            Type result;
            if (types.TryGetValue(name, out result)) return result;
            result = PrimitiveType(name) ?? FindType(name);
            if (result == null && name.IndexOf('.') < 0)
                result = FindType("UnityEngine." + name);
            if (result == null) throw Error(ErrorKind.NameError, "Unity type not found: " + name);
            types.Add(name, result);
            return result;
        }

        private static Type PrimitiveType(string name)
        {
            switch (name)
            {
                case "bool": case "System.Boolean": return typeof(bool);
                case "byte": case "System.Byte": return typeof(byte);
                case "sbyte": case "System.SByte": return typeof(sbyte);
                case "short": case "System.Int16": return typeof(short);
                case "ushort": case "System.UInt16": return typeof(ushort);
                case "int": case "System.Int32": return typeof(int);
                case "uint": case "System.UInt32": return typeof(uint);
                case "long": case "System.Int64": return typeof(long);
                case "ulong": case "System.UInt64": return typeof(ulong);
                case "float": case "System.Single": return typeof(float);
                case "double": case "System.Double": return typeof(double);
                case "decimal": case "System.Decimal": return typeof(decimal);
                case "char": case "System.Char": return typeof(char);
                case "string": case "System.String": return typeof(string);
                case "object": case "System.Object": return typeof(object);
                default: return null;
            }
        }

        private Type FindType(string name)
        {
            Type result = null;
            foreach (Assembly assembly in AppDomain.CurrentDomain.GetAssemblies())
            {
                string assemblyName = assembly.GetName().Name;
                if (!additionalAssemblies.Contains(assembly) && assemblyName != "UnityEngine" &&
                    !assemblyName.StartsWith("UnityEngine.", StringComparison.Ordinal) &&
                    !assemblyName.StartsWith("Unity.", StringComparison.Ordinal))
                    continue;
                Type found = assembly.GetType(name, false);
                if (found == null || !found.IsVisible || found.ContainsGenericParameters) continue;
                if (result != null && result != found)
                    throw Error(ErrorKind.ValueError, "More than one assembly provides " + name);
                result = found;
            }
            return result;
        }

        private Type TypeOf(object value)
        {
            var token = Unwrap(value) as TypeToken;
            return token == null ? ResolveType(Text(value)) : token.Type;
        }

        private Type Target(object value, out object instance)
        {
            instance = Unwrap(value);
            var token = instance as TypeToken;
            if (token != null)
            {
                instance = null;
                return token.Type;
            }
            if (IsMissing(instance)) throw Error(ErrorKind.ValueError, "Unity object is None or destroyed");
            return instance.GetType();
        }

        private MemberInfo[] Members(Type type, string name, bool isStatic)
        {
            Dictionary<string, MemberInfo[]> cache;
            if (!members.TryGetValue(type, out cache))
            {
                cache = new Dictionary<string, MemberInfo[]>(StringComparer.Ordinal);
                members.Add(type, cache);
            }
            string key = (isStatic ? "+" : "-") + name;
            MemberInfo[] result;
            if (!cache.TryGetValue(key, out result))
            {
                result = type.GetMember(name, Public | (isStatic ? BindingFlags.Static : BindingFlags.Instance));
                cache.Add(key, result);
            }
            return result;
        }

        private object ReadMember(object[] args)
        {
            object instance;
            Type type = Target(args[0], out instance);
            string name = Text(args[1]);
            foreach (MemberInfo member in Members(type, name, instance == null))
            {
                var field = member as FieldInfo;
                if (field != null) return Wrap(field.GetValue(instance));
                var property = member as PropertyInfo;
                if (property != null && property.GetIndexParameters().Length == 0 &&
                    property.GetGetMethod() != null)
                    return Wrap(property.GetValue(instance, null));
            }
            throw Error(ErrorKind.NameError, "Readable member not found: " + type.Name + "." + name);
        }

        private object WriteMember(object[] args)
        {
            object instance;
            Type type = Target(args[0], out instance);
            string name = Text(args[1]);
            foreach (MemberInfo member in Members(type, name, instance == null))
            {
                var field = member as FieldInfo;
                if (field != null && !field.IsInitOnly && !field.IsLiteral)
                {
                    field.SetValue(instance, ConvertValue(args[2], field.FieldType));
                    return args[0];
                }
                var property = member as PropertyInfo;
                if (property != null && property.GetIndexParameters().Length == 0 &&
                    property.GetSetMethod() != null)
                {
                    property.SetValue(instance, ConvertValue(args[2], property.PropertyType), null);
                    return args[0];
                }
            }
            throw Error(ErrorKind.NameError, "Writable member not found: " + type.Name + "." + name);
        }

        private object Construct(object[] args)
        {
            Type type = TypeOf(args[0]);
            if (type.IsValueType && args.Length == 1) return Wrap(Activator.CreateInstance(type));
            var selection = Select(type.GetConstructors(), args, 1, type.Name);
            var result = ((ConstructorInfo)selection.Method).Invoke(selection.Values);
            selection.CopyBack();
            return Wrap(result);
        }

        private object Call(object[] args, bool generic)
        {
            object instance;
            Type type = Target(args[0], out instance);
            string name = Text(args[1]);
            Type[] typeArguments = generic ? TypeArguments(args[2]) : null;
            var candidates = new List<MethodBase>();
            foreach (MemberInfo member in Members(type, name, instance == null))
            {
                var method = member as MethodInfo;
                if (method == null || method.ReturnType.IsByRef || method.ReturnType.IsPointer) continue;
                if (generic)
                {
                    if (!method.IsGenericMethodDefinition || method.GetGenericArguments().Length != typeArguments.Length)
                        continue;
                    try { method = method.MakeGenericMethod(typeArguments); }
                    catch (ArgumentException) { continue; }
                }
                if (!method.ContainsGenericParameters) candidates.Add(method);
            }
            if (candidates.Count == 0)
                throw Error(ErrorKind.NameError, "Method not found: " + type.Name + "." + name);
            var selection = Select(candidates, args, generic ? 3 : 2, type.Name + "." + name);
            var methodInfo = (MethodInfo)selection.Method;
            if (instance is UnityEngine.Events.UnityEventBase && args.Length == 3 && vm.IsFunction(args[2]))
            {
                var handler = selection.Values[0] as Delegate;
                if (handler != null && name == "AddListener")
                {
                    MethodInfo removal = type.GetMethod("RemoveListener", new[] { handler.GetType() });
                    if (removal != null)
                    {
                        methodInfo.Invoke(instance, selection.Values);
                        unityListeners.Add(new UnityListener { Target = instance, Function = args[2],
                            Delegate = handler, Remove = removal });
                        return null;
                    }
                }
                if (handler != null && name == "RemoveListener")
                {
                    for (int i = unityListeners.Count - 1; i >= 0; --i)
                    {
                        UnityListener listener = unityListeners[i];
                        if (!ReferenceEquals(listener.Target, instance) || !Equals(listener.Function, args[2]))
                            continue;
                        listener.Remove.Invoke(instance, new object[] { listener.Delegate });
                        unityListeners.RemoveAt(i);
                    }
                    return null;
                }
            }
            object result = methodInfo.Invoke(instance, selection.Values);
            selection.CopyBack();
            return Wrap(result);
        }

        private Type[] TypeArguments(object value)
        {
            var table = value as Table;
            if (table == null) throw Error(ErrorKind.TypeError, "Expected a zero-based table of type arguments");
            var result = new Type[table.Count];
            for (int i = 0; i < result.Length; ++i) result[i] = TypeOf(table[i]);
            return result;
        }

        private sealed class Selection
        {
            internal MethodBase Method;
            internal object[] Values;
            internal Reference[] References;
            internal int Score;

            internal void CopyBack()
            {
                for (int i = 0; i < References.Length; ++i)
                    if (References[i] != null) References[i].Value = Values[i];
            }
        }

        private Selection Select(IEnumerable<MethodBase> methods, object[] args, int start, string name)
        {
            Selection best = null;
            bool ambiguous = false;
            foreach (MethodBase method in methods)
            {
                var match = Match(method, args, start);
                if (match == null) continue;
                if (best == null || match.Score < best.Score)
                {
                    best = match;
                    ambiguous = false;
                }
                else if (match.Score == best.Score && !match.Method.Equals(best.Method))
                {
                    Type a = best.Method.DeclaringType;
                    Type b = match.Method.DeclaringType;
                    if (a != b && a.IsAssignableFrom(b) && SameSignature(best.Method, match.Method))
                    {
                        best = match;
                        ambiguous = false;
                    }
                    else if (a == b || !b.IsAssignableFrom(a) || !SameSignature(best.Method, match.Method))
                        ambiguous = true;
                }
            }
            if (best == null) throw Error(ErrorKind.TypeError, "No matching overload for " + name);
            if (ambiguous) throw Error(ErrorKind.TypeError, "Ambiguous overload for " + name + "; use unity.cast");
            return best;
        }

        private static bool SameSignature(MethodBase a, MethodBase b)
        {
            var left = a.GetParameters();
            var right = b.GetParameters();
            if (left.Length != right.Length) return false;
            for (int i = 0; i < left.Length; ++i)
                if (left[i].ParameterType != right[i].ParameterType) return false;
            return true;
        }

        private Selection Match(MethodBase method, object[] args, int start)
        {
            ParameterInfo[] parameters = method.GetParameters();
            int count = args.Length - start;
            if (count > parameters.Length && (parameters.Length == 0 ||
                !parameters[parameters.Length - 1].IsDefined(typeof(ParamArrayAttribute), false)))
                return null;
            var result = new Selection { Method = method, Values = new object[parameters.Length],
                                         References = new Reference[parameters.Length] };
            for (int i = 0; i < parameters.Length; ++i)
            {
                ParameterInfo parameter = parameters[i];
                Type type = parameter.ParameterType;
                if (parameter.IsDefined(typeof(ParamArrayAttribute), false))
                {
                    if (FillParams(type, args, start + i, result, i)) continue;
                    return null;
                }
                if (i >= count)
                {
                    if (!parameter.IsOptional) return null;
                    result.Values[i] = parameter.DefaultValue;
                    result.Score += 8;
                    continue;
                }
                object arg = args[start + i];
                if (type.IsByRef)
                {
                    var reference = Unwrap(arg) as Reference;
                    if (reference == null) return null;
                    type = type.GetElementType();
                    result.References[i] = reference;
                    if (parameter.IsOut)
                    {
                        result.Values[i] = null;
                        continue;
                    }
                    arg = reference.Value;
                }
                int score;
                if (!TryConvert(arg, type, out result.Values[i], out score)) return null;
                result.Score += score;
            }
            return result;
        }

        private bool FillParams(Type type, object[] args, int start, Selection result, int index)
        {
            int count = Math.Max(0, args.Length - start);
            int score;
            if (count == 1 && TryConvert(args[start], type, out result.Values[index], out score))
            {
                result.Score += score + 2;
                return true;
            }
            Type itemType = type.GetElementType();
            Array items = Array.CreateInstance(itemType, count);
            result.Score += 8;
            for (int i = 0; i < count; ++i)
            {
                object item;
                if (!TryConvert(args[start + i], itemType, out item, out score)) return false;
                result.Score += score;
                items.SetValue(item, i);
            }
            result.Values[index] = items;
            return true;
        }

        private object ConvertValue(object value, Type type)
        {
            object converted;
            int score;
            if (!TryConvert(value, type, out converted, out score))
                throw Error(ErrorKind.TypeError, "Cannot convert the value to " + type.Name);
            return converted;
        }

        private static bool IsNumber(Type type)
        {
            if (type.IsEnum) return false;
            switch (Type.GetTypeCode(type))
            {
                case TypeCode.Byte: case TypeCode.SByte: case TypeCode.Int16: case TypeCode.UInt16:
                case TypeCode.Int32: case TypeCode.UInt32: case TypeCode.Int64: case TypeCode.UInt64:
                case TypeCode.Single: case TypeCode.Double: case TypeCode.Decimal: return true;
                default: return false;
            }
        }

        private bool TryConvert(object value, Type type, out object result, out int score, int depth = 0)
        {
            var handle = value as HostHandle;
            var typed = handle == null ? null : handle.Value as TypedValue;
            object raw = Unwrap(value);
            var token = raw as TypeToken;
            if (token != null) raw = token.Type;
            result = null;
            score = 0;
            if (depth >= 16 || type.IsPointer || type.ContainsGenericParameters) return false;
            if (typed != null)
            {
                if (!type.IsAssignableFrom(typed.Type)) return false;
                return Assign(IsMissing(raw) ? null : raw, type == typed.Type ? 0 : 1, out result, out score);
            }
            if (IsMissing(raw))
            {
                score = 4;
                return !type.IsValueType || Nullable.GetUnderlyingType(type) != null;
            }
            Type source = raw.GetType();
            if (source == type) return Assign(raw, 0, out result, out score);
            if (type.IsAssignableFrom(source))
                return Assign(raw, type == typeof(object) ? 12 : 1, out result, out score);
            Type underlying = Nullable.GetUnderlyingType(type);
            if (underlying != null)
                return TryConvert(value, underlying, out result, out score, depth + 1);
            if (type.IsEnum && raw is string)
            {
                try { return Assign(Enum.Parse(type, (string)raw, false), 4, out result, out score); }
                catch (ArgumentException) { return false; }
                catch (OverflowException) { return false; }
            }
            if (type == typeof(char) && raw is string && ((string)raw).Length == 1)
                return Assign(((string)raw)[0], 3, out result, out score);
            if ((IsNumber(type) || type.IsEnum) && IsNumber(source))
                return ConvertNumber(raw, type, out result, out score);
            if (type.IsArray && type.GetArrayRank() == 1 && raw is Table)
                return ConvertArray((Table)raw, type.GetElementType(), out result, out score, depth);
            if (typeof(Delegate).IsAssignableFrom(type))
            {
                Delegate callback = CreateCallback(type, value);
                if (callback != null) return Assign(callback, 5, out result, out score);
            }
            return false;
        }

        private static bool Assign(object value, int cost, out object result, out int score)
        {
            result = value;
            score = cost;
            return true;
        }

        private static bool ConvertNumber(object value, Type target, out object result, out int score)
        {
            Type type = target.IsEnum ? Enum.GetUnderlyingType(target) : target;
            double number = Convert.ToDouble(value, CultureInfo.InvariantCulture);
            bool integral = type != typeof(float) && type != typeof(double) && type != typeof(decimal);
            result = null;
            score = 0;
            if (integral && (double.IsInfinity(number) || Math.Truncate(number) != number)) return false;
            try
            {
                object converted = Convert.ChangeType(value, type, CultureInfo.InvariantCulture);
                if (converted is float && float.IsInfinity((float)converted) && !double.IsInfinity(number))
                    return false;
                return Assign(target.IsEnum ? Enum.ToObject(target, converted) : converted,
                              target.IsEnum ? 6 : type == typeof(int) ? 2 : type == typeof(float) ? 3 : 4,
                              out result, out score);
            }
            catch (OverflowException) { return false; }
        }

        private bool ConvertArray(Table table, Type itemType, out object result, out int score, int depth)
        {
            var array = Array.CreateInstance(itemType, table.Count);
            result = null;
            score = 6;
            for (int i = 0; i < table.Count; ++i)
            {
                object item, converted;
                int cost;
                if (!table.TryGet(i, out item) || !TryConvert(item, itemType, out converted, out cost, depth + 1))
                    return false;
                array.SetValue(converted, i);
            }
            result = array;
            return true;
        }

        private object Cast(object[] args)
        {
            Type type = TypeOf(args[0]);
            object value = ConvertValue(Unwrap(args[1]), type);
            return new HostHandle(new TypedValue(type, value));
        }

        private static int CollectionIndex(object value, int count)
        {
            object raw = Unwrap(value);
            if (!(raw is double) && !(raw is int)) throw Error(ErrorKind.TypeError, "Expected an integer index");
            double index = Convert.ToDouble(raw, CultureInfo.InvariantCulture);
            if (index < 0 || index >= count || Math.Truncate(index) != index)
                throw Error(ErrorKind.KeyError, "Collection index is out of range");
            return (int)index;
        }

        private object Index(object[] args, bool write)
        {
            object instance;
            Type type = Target(args[0], out instance);
            if (instance is Array && ((Array)instance).Rank != 1)
                throw Error(ErrorKind.TypeError, "Expected a one-dimensional array");
            if (instance is Array)
            {
                var array = (Array)instance;
                int index = CollectionIndex(args[1], array.Length);
                if (write) array.SetValue(ConvertValue(args[2], type.GetElementType()), index);
                else return Wrap(array.GetValue(index));
                return null;
            }
            var values = new object[args.Length];
            Array.Copy(args, 1, values, 2, args.Length - 1);
            values[0] = args[0];
            values[1] = write ? "set_Item" : "get_Item";
            return Call(values, false);
        }

        private object Count(object[] args)
        {
            object value = Unwrap(args[0]);
            var collection = value as ICollection;
            if (collection != null) return (double)collection.Count;
            if (value is Table) return (double)((Table)value).Count;
            if (value is string) return (double)((string)value).Length;
            return ReadMember(new object[] { args[0], "Count" });
        }

        [Preserve]
        private sealed class Callback
        {
            private readonly UnityBindings bridge;
            private readonly object function;
            internal Callback(UnityBindings bridge, object function) { this.bridge = bridge; this.function = function; }

            private void Invoke(params object[] args)
            {
                if (!bridge.disposed) bridge.vm.Call(function, args);
            }
            [Preserve] public void Run() { Invoke(); }
            [Preserve] public void RunOne<T>(T first) { Invoke(Wrap(first)); }
            [Preserve] public void RunTwo<T, U>(T first, U second) { Invoke(Wrap(first), Wrap(second)); }
            [Preserve] public void RunThree<T, U, V>(T first, U second, V third)
            {
                Invoke(Wrap(first), Wrap(second), Wrap(third));
            }
            [Preserve] public void RunFour<T, U, V, W>(T first, U second, V third, W fourth)
            {
                Invoke(Wrap(first), Wrap(second), Wrap(third), Wrap(fourth));
            }
        }

        private Delegate CreateCallback(Type type, object function)
        {
            if (!vm.IsFunction(function)) return null;
            MethodInfo invoke = type.GetMethod("Invoke");
            if (invoke == null || invoke.ReturnType != typeof(void)) return null;
            ParameterInfo[] parameters = invoke.GetParameters();
            string method;
            switch (parameters.Length)
            {
                case 0: method = nameof(Callback.Run); break;
                case 1: method = nameof(Callback.RunOne); break;
                case 2: method = nameof(Callback.RunTwo); break;
                case 3: method = nameof(Callback.RunThree); break;
                case 4: method = nameof(Callback.RunFour); break;
                default: return null;
            }
            MethodInfo adapter = typeof(Callback).GetMethod(method);
            if (parameters.Length != 0)
            {
                var types = new Type[parameters.Length];
                for (int i = 0; i < types.Length; ++i)
                {
                    types[i] = parameters[i].ParameterType;
                    if (types[i].IsByRef || types[i].IsPointer) return null;
                }
                adapter = adapter.MakeGenericMethod(types);
            }
            return Delegate.CreateDelegate(type, new Callback(this, function), adapter, false);
        }

        private object Listen(object[] args)
        {
            object instance;
            Type type = Target(args[0], out instance);
            string name = Text(args[1]);
            foreach (MemberInfo member in Members(type, name, instance == null))
            {
                var definition = member as EventInfo;
                if (definition == null || definition.GetAddMethod() == null || definition.GetRemoveMethod() == null)
                    continue;
                Delegate listener = CreateCallback(definition.EventHandlerType, args[2]);
                if (listener == null) throw Error(ErrorKind.TypeError, "Unsupported event callback signature");
                definition.AddEventHandler(instance, listener);
                var subscription = new Subscription { Remove = () => definition.RemoveEventHandler(instance, listener) };
                subscriptions.Add(subscription);
                return new HostHandle(subscription);
            }
            throw Error(ErrorKind.NameError, "Event not found: " + type.Name + "." + name);
        }

        private object Unlisten(object[] args)
        {
            var subscription = Unwrap(args[0]) as Subscription;
            if (subscription == null || !subscriptions.Contains(subscription))
                throw Error(ErrorKind.ValueError, "Expected an active subscription from this bridge");
            subscription.Remove();
            subscriptions.Remove(subscription);
            return null;
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            foreach (Subscription subscription in subscriptions)
            {
                try { subscription.Remove(); }
                catch (Exception error) { UnityEngine.Debug.LogException(error); }
            }
            subscriptions.Clear();
            foreach (UnityListener listener in unityListeners)
            {
                try { listener.Remove.Invoke(listener.Target, new object[] { listener.Delegate }); }
                catch (Exception error) { UnityEngine.Debug.LogException(error); }
            }
            unityListeners.Clear();
        }
    }
}
