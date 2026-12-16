using System;
using System.Collections.Generic;
using System.Globalization;
using System.Text;

namespace Snakelet
{
    public enum ErrorKind
    {
        SyntaxError, KeyError, TypeError, NameError, ValueError,
        ZeroDivisionError, RuntimeError
    }

    public sealed class ScriptException : Exception
    {
        public ErrorKind Kind { get; private set; }
        public string ScriptName { get; private set; }
        public int Line { get; private set; }

        public ScriptException(ErrorKind kind, string message)
            : this(kind, message, null, 0) { }

        public ScriptException(ErrorKind kind, string message, string scriptName, int line)
            : base(message)
        {
            Kind = kind;
            ScriptName = scriptName;
            Line = line;
        }
    }

    public sealed class Table
    {
        private readonly Dictionary<object, object> values = new Dictionary<object, object>();
        public int Count { get { return values.Count; } }

        public object this[object key]
        {
            get
            {
                object normalized = Key(key);
                object value;
                if (!values.TryGetValue(normalized, out value))
                    throw Vm.MissingKey(normalized);
                return value;
            }
            set { values[Key(key)] = Vm.Normalize(value); }
        }

        public bool Contains(object key) { return values.ContainsKey(Key(key)); }
        public bool TryGet(object key, out object value) { return values.TryGetValue(Key(key), out value); }
        public bool Remove(object key) { return values.Remove(Key(key)); }

        internal void Delete(object key)
        {
            object normalized = Key(key);
            if (!values.Remove(normalized))
                throw Vm.MissingKey(normalized);
        }

        internal Table KeySnapshot()
        {
            var keys = new Table();
            double index = 0;
            foreach (object key in values.Keys)
                keys.values.Add(index++, key);
            return keys;
        }

        private static object Key(object key)
        {
            key = Vm.Normalize(key);
            if (key is string)
                return key;
            if (!(key is double))
                throw Vm.WrongType("Table keys must be strings or whole numbers", key);
            return Vm.Integer(key, "Table key");
        }
    }

    public sealed class HostHandle
    {
        public object Value { get; private set; }
        public HostHandle(object value) { Value = value; }
    }

    public sealed class Vm
    {
        public delegate object NativeFunction(Vm vm, object[] arguments);

        private const int MaxDepth = 64;
        private const int MaxArguments = 32;
        private const double MaxInteger = 9007199254740991.0;
        private readonly Dictionary<string, object> globals = new Dictionary<string, object>(StringComparer.Ordinal);
        private readonly Dictionary<string, object> hostGlobals = new Dictionary<string, object>(StringComparer.Ordinal);
        private readonly Dictionary<string, Table> modules = new Dictionary<string, Table>(StringComparer.Ordinal);
        private readonly HashSet<string> loading = new HashSet<string>(StringComparer.Ordinal);
        private Dictionary<string, object> scope;
        private readonly Action<string> output;
        private int callDepth;
        public Func<string, string> ModuleLoader { get; set; }

        public Vm(Action<string> output = null)
        {
            this.output = output;
            scope = globals;
            globals.Add("print", new NativeFunction(Print));
            globals.Add("len", new NativeFunction(Length));
            globals.Add("keys", new NativeFunction(Keys));
            globals.Add("str", UnaryBuiltin("str", value => value is double && (double)value == 0 ? "0" : Format(value)));
            globals.Add("number", UnaryBuiltin("number", ParseNumber));
            globals.Add("type", UnaryBuiltin("type", TypeName));
            globals.Add("substr", new NativeFunction(Substring));
            globals.Add("find", new NativeFunction(FindText));
            globals.Add("split", new NativeFunction(SplitText));
            globals.Add("join", new NativeFunction(JoinText));
            globals.Add("replace", new NativeFunction(ReplaceText));
            globals.Add("trim", UnaryBuiltin("trim", TrimText));
            globals.Add("min", new NativeFunction((vm, values) => Extremum(values, true)));
            globals.Add("max", new NativeFunction((vm, values) => Extremum(values, false)));
            AddUnaryMath("abs", Math.Abs);
            AddUnaryMath("floor", Math.Floor);
            AddUnaryMath("ceil", Math.Ceiling);
            AddUnaryMath("sqrt", SquareRoot);
            AddUnaryMath("sin", Math.Sin);
            AddUnaryMath("cos", Math.Cos);
            globals.Add("atan2", new NativeFunction(Atan2));
            foreach (var entry in globals)
                hostGlobals.Add(entry.Key, entry.Value);
        }

        public object GetGlobal(string name)
        {
            object value;
            if (!globals.TryGetValue(name, out value))
                throw new ScriptException(ErrorKind.NameError, "Undefined name '" + name + "'");
            return value;
        }

        public bool TryGetGlobal(string name, out object value) { return globals.TryGetValue(name, out value); }

        public bool IsFunction(object value)
        {
            var closure = value as Closure;
            return value is NativeFunction || closure != null && closure.Owner == this;
        }

        public void SetGlobal(string name, object value)
        {
            value = Normalize(value);
            globals[name] = value;
            hostGlobals[name] = value;
        }

        public void Evaluate(string source, string name = null)
        {
            if (source == null)
                throw new ArgumentNullException("source");
            EvaluateInScope(source, name, globals);
        }

        private void EvaluateInScope(string source, string name, Dictionary<string, object> target)
        {
            var previous = scope;
            scope = target;
            try { Execute(new Parser(source, name).Parse(), null, name, null); }
            finally { scope = previous; }
        }

        private Table Import(string name)
        {
            Table module;
            if (modules.TryGetValue(name, out module))
                return module;
            object hostValue;
            if (hostGlobals.TryGetValue(name, out hostValue) && hostValue is Table)
                return (Table)hostValue;
            if (loading.Contains(name))
                throw new ScriptException(ErrorKind.RuntimeError, "Circular import of module " + name);
            if (ModuleLoader == null)
                throw new ScriptException(ErrorKind.RuntimeError, "No module loader for " + name);
            if (callDepth == MaxDepth)
                throw new ScriptException(ErrorKind.RuntimeError, "Too many nested imports while loading " + name);
            loading.Add(name);
            ++callDepth;
            try
            {
                string source;
                try { source = ModuleLoader(name); }
                catch (OutOfMemoryException) { throw; }
                catch (Exception error)
                {
                    throw new ScriptException(ErrorKind.RuntimeError,
                        "Cannot load module " + name + ": " + error.Message);
                }
                if (source == null)
                    throw new ScriptException(ErrorKind.RuntimeError, "Cannot load module " + name);
                var moduleScope = new Dictionary<string, object>(StringComparer.Ordinal);
                EvaluateInScope(source, name, moduleScope);
                object exported;
                if (!moduleScope.TryGetValue(name, out exported) || !(exported is Table))
                    throw new ScriptException(ErrorKind.RuntimeError, "Module must define a global table named " + name);
                module = (Table)exported;
                modules.Add(name, module);
                return module;
            }
            finally
            {
                --callDepth;
                loading.Remove(name);
            }
        }

        // Keeping the returned function object keeps its captured values alive.
        public object Call(object function, params object[] arguments)
        {
            if (arguments == null)
                throw new ArgumentNullException("arguments");
            var values = new object[arguments.Length];
            for (int i = 0; i < values.Length; ++i)
                values[i] = Normalize(arguments[i]);
            return Invoke(function, values, null, 0);
        }

        internal static object Normalize(object value)
        {
            if (value == null || value is bool || value is string || value is Table ||
                value is NativeFunction || value is Closure || value is HostHandle)
                return value;
            double number;
            if (value is double)
                number = (double)value;
            else if (value is float || value is int || value is uint || value is long ||
                     value is ulong || value is short || value is ushort || value is byte || value is sbyte)
                number = Convert.ToDouble(value, CultureInfo.InvariantCulture);
            else
                throw new ScriptException(ErrorKind.TypeError, "Wrap host objects in HostHandle");
            return Finite(number);
        }

        internal static double Integer(object value, string role)
        {
            if (!(value is double))
                throw WrongType(role + " must be a whole number", value);
            double number = (double)value;
            if (!(number >= -MaxInteger && number <= MaxInteger))
                throw new ScriptException(ErrorKind.ValueError,
                    role + " must be between -9007199254740991 and 9007199254740991, got " + Format(number));
            if (Math.Floor(number) != number)
                throw new ScriptException(ErrorKind.ValueError, role + " must be a whole number, got " + Format(number));
            return number;
        }

        private static double Finite(double number)
        {
            if (double.IsInfinity(number) || double.IsNaN(number))
                throw new ScriptException(ErrorKind.ValueError, "Number is out of range");
            return number;
        }

        internal static ScriptException WrongType(string expected, object value)
        {
            return new ScriptException(ErrorKind.TypeError, expected + ", got " + TypeName(value));
        }

        private static void CheckArity(string name, int minimum, int maximum, int count)
        {
            if (count >= minimum && count <= maximum)
                return;
            string expected = minimum.ToString(CultureInfo.InvariantCulture);
            if (maximum == int.MaxValue)
                expected = "at least " + expected;
            else if (minimum != maximum)
                expected += " to " + maximum.ToString(CultureInfo.InvariantCulture);
            string units = minimum == 1 && maximum == 1 ? " argument" : " arguments";
            throw new ScriptException(ErrorKind.TypeError, "Function " + Quote(name) + " takes " +
                expected + units + ", got " + count.ToString(CultureInfo.InvariantCulture));
        }

        internal static ScriptException MissingKey(object key)
        {
            var text = key as string;
            return new ScriptException(ErrorKind.KeyError, "Table has no key " +
                (text != null ? Quote(text) : Format(key)));
        }

        private static string Quote(string text)
        {
            var preview = new StringBuilder().Append('\'');
            int offset = 0;
            for (int count = 0; offset < text.Length && count < 40; ++count)
            {
                char c = text[offset];
                int width = CodePointWidth(text, offset);
                switch (c)
                {
                    case '\'': case '\\': preview.Append('\\').Append(c); break;
                    case '\n': preview.Append("\\n"); break;
                    case '\r': preview.Append("\\r"); break;
                    case '\t': preview.Append("\\t"); break;
                    default:
                        if (c < 32 || c == 127)
                            preview.Append("\\x").Append(((int)c).ToString("x2", CultureInfo.InvariantCulture));
                        else
                            preview.Append(text, offset, width);
                        break;
                }
                offset += width;
            }
            if (offset < text.Length)
                preview.Append("...");
            return preview.Append('\'').ToString();
        }

        private static double Number(object value, string expected)
        {
            if (!(value is double))
                throw WrongType(expected, value);
            return (double)value;
        }

        private static Table RequireTable(object value, string expected)
        {
            var table = value as Table;
            if (table == null)
                throw WrongType(expected, value);
            return table;
        }

        private static bool Truth(object value) { return value != null && !Equals(value, false); }

        private object Print(Vm vm, object[] values)
        {
            if (output == null)
                throw new ScriptException(ErrorKind.RuntimeError, "The host could not write output");
            var line = new StringBuilder();
            for (int i = 0; i < values.Length; ++i)
                line.Append(Format(values[i]));
            line.Append('\n');
            output(line.ToString());
            return null;
        }

        private static object Length(Vm vm, object[] values)
        {
            CheckArity("len", 1, 1, values.Length);
            var text = values[0] as string;
            if (text != null)
            {
                int length = 0;
                for (int i = 0; i < text.Length; i += CodePointWidth(text, i))
                    ++length;
                return (double)length;
            }
            var table = values[0] as Table;
            if (table != null)
                return (double)table.Count;
            throw WrongType("len expects a string or table", values[0]);
        }

        private static object Keys(Vm vm, object[] values)
        {
            CheckArity("keys", 1, 1, values.Length);
            return RequireTable(values[0], "keys expects a table").KeySnapshot();
        }

        private static int CodePointWidth(string text, int index)
        {
            return char.IsSurrogatePair(text, index) ? 2 : 1;
        }

        private static int AdvanceText(string text, int offset, double count)
        {
            while (offset < text.Length && count > 0)
            {
                offset += CodePointWidth(text, offset);
                --count;
            }
            return offset;
        }

        private static object Substring(Vm vm, object[] values)
        {
            CheckArity("substr", 2, 3, values.Length);
            string text = RequireString(values[0], "substr text must be a string");
            double start = Integer(values[1], "substr start");
            double length = values.Length == 3 ? Integer(values[2], "substr length") : 0;
            if (start < 0 || length < 0)
                throw new ScriptException(ErrorKind.ValueError, "substr expects non-negative bounds");
            int first = AdvanceText(text, 0, start);
            int end = values.Length == 3 ? AdvanceText(text, first, length) : text.Length;
            return text.Substring(first, end - first);
        }

        private static string RequireString(object value, string expected)
        {
            var text = value as string;
            if (text == null)
                throw WrongType(expected, value);
            return text;
        }

        // Match the Unicode White_Space set used by the C runtime.
        private static bool TextSpace(char c)
        {
            return (c >= 0x09 && c <= 0x0d) || c == 0x20 || c == 0x85 || c == 0xa0 ||
                c == 0x1680 || (c >= 0x2000 && c <= 0x200a) || c == 0x2028 ||
                c == 0x2029 || c == 0x202f || c == 0x205f || c == 0x3000;
        }

        private static object TrimText(object value)
        {
            string text = RequireString(value, "trim text must be a string");
            int first = 0, end = text.Length;
            while (first < end && TextSpace(text[first]))
                ++first;
            while (end > first && TextSpace(text[end - 1]))
                --end;
            return text.Substring(first, end - first);
        }

        private static bool IsCodePointBoundary(string text, int offset)
        {
            return offset == 0 || offset == text.Length || !char.IsSurrogatePair(text, offset - 1);
        }

        private static int FindMatch(string text, string needle, int offset)
        {
            int match = text.IndexOf(needle, offset, StringComparison.Ordinal);
            while (match >= 0)
            {
                if (IsCodePointBoundary(text, match) && IsCodePointBoundary(text, match + needle.Length))
                    return match;
                match = text.IndexOf(needle, match + 1, StringComparison.Ordinal);
            }
            return -1;
        }

        private static object FindText(Vm vm, object[] values)
        {
            CheckArity("find", 2, 3, values.Length);
            string text = RequireString(values[0], "find text must be a string");
            string needle = RequireString(values[1], "find needle must be a string");
            double start = values.Length == 3 ? Integer(values[2], "find start") : 0;
            if (start < 0)
                throw new ScriptException(ErrorKind.ValueError, "find expects a non-negative start");
            int index = 0, offset = 0;
            for (; offset < text.Length && index < start; ++index)
                offset += CodePointWidth(text, offset);
            if (index < start)
                return null;
            int match = FindMatch(text, needle, offset);
            if (match < 0)
                return null;
            for (; offset < match; ++index)
                offset += CodePointWidth(text, offset);
            return (double)index;
        }

        private static object SplitText(Vm vm, object[] values)
        {
            CheckArity("split", 2, 3, values.Length);
            string text = RequireString(values[0], "split text must be a string");
            string separator = RequireString(values[1], "split separator must be a string");
            if (separator.Length == 0)
                throw new ScriptException(ErrorKind.ValueError, "split separator cannot be empty");
            double limit = values.Length == 3 ? Integer(values[2], "split maxsplit") : -1;
            if (limit < -1)
                throw new ScriptException(ErrorKind.ValueError, "maxsplit must be -1 or non-negative");
            var parts = new Table();
            int offset = 0, index = 0;
            while (limit != 0)
            {
                int match = FindMatch(text, separator, offset);
                if (match < 0)
                    break;
                parts[(double)index++] = text.Substring(offset, match - offset);
                offset = match + separator.Length;
                if (limit > 0)
                    --limit;
            }
            parts[(double)index] = text.Substring(offset);
            return parts;
        }

        private static object JoinText(Vm vm, object[] values)
        {
            CheckArity("join", 2, 2, values.Length);
            var table = RequireTable(values[0], "join items must be a table");
            string separator = RequireString(values[1], "join separator must be a string");
            var parts = new string[table.Count];
            for (int i = 0; i < parts.Length; ++i)
            {
                if (!table.Contains((double)i))
                    throw new ScriptException(ErrorKind.KeyError, "join needs consecutive numeric keys from 0");
            }
            for (int i = 0; i < parts.Length; ++i)
                parts[i] = RequireString(table[(double)i], "join table values must be strings");
            return string.Join(separator, parts);
        }

        private static object ReplaceText(Vm vm, object[] values)
        {
            CheckArity("replace", 3, 3, values.Length);
            string text = RequireString(values[0], "replace text must be a string");
            string old = RequireString(values[1], "replace search text must be a string");
            string replacement = RequireString(values[2], "replace replacement must be a string");
            if (old == replacement)
                return text;
            if (old.Length == 0)
            {
                var result = new StringBuilder().Append(replacement);
                for (int i = 0; i < text.Length;)
                {
                    int width = CodePointWidth(text, i);
                    result.Append(text, i, width).Append(replacement);
                    i += width;
                }
                return result.ToString();
            }
            int offset = 0, match = FindMatch(text, old, 0);
            if (match < 0)
                return text;
            var output = new StringBuilder();
            do
            {
                output.Append(text, offset, match - offset).Append(replacement);
                offset = match + old.Length;
                match = FindMatch(text, old, offset);
            }
            while (match >= 0);
            return output.Append(text, offset, text.Length - offset).ToString();
        }

        private void AddUnaryMath(string name, Func<double, double> operation)
        {
            globals.Add(name, new NativeFunction((vm, values) =>
            {
                CheckArity(name, 1, 1, values.Length);
                if (!(values[0] is double))
                    throw WrongType(name + " expects a number", values[0]);
                return operation((double)values[0]);
            }));
        }

        private static NativeFunction UnaryBuiltin(string name, Func<object, object> operation)
        {
            return (vm, values) =>
            {
                CheckArity(name, 1, 1, values.Length);
                return operation(values[0]);
            };
        }

        private static object ParseNumber(object value)
        {
            if (value is double)
                return value;
            var text = value as string;
            if (text == null)
                throw WrongType("number expects a string or number", value);
            const NumberStyles style = NumberStyles.AllowLeadingWhite | NumberStyles.AllowTrailingWhite |
                NumberStyles.AllowLeadingSign | NumberStyles.AllowDecimalPoint | NumberStyles.AllowExponent;
            double number;
            // Some .NET versions accept a trailing NUL in numeric text.
            if (text.IndexOf('\0') >= 0 ||
                !double.TryParse(text, style, CultureInfo.InvariantCulture, out number) ||
                double.IsInfinity(number) || double.IsNaN(number))
                throw new ScriptException(ErrorKind.ValueError, "number cannot convert " + Quote(text) + " to a finite number");
            return number;
        }

        private static string TypeName(object value)
        {
            if (value == null) return "none";
            if (value is bool) return "boolean";
            if (value is double) return "number";
            if (value is string) return "string";
            if (value is Table) return "table";
            if (value is HostHandle) return "handle";
            return "function";
        }

        private static double Extremum(object[] values, bool minimum)
        {
            CheckArity(minimum ? "min" : "max", 2, int.MaxValue, values.Length);
            double result = Number(values[0], "Expected a numeric argument");
            for (int i = 1; i < values.Length; ++i)
            {
                double value = Number(values[i], "Expected a numeric argument");
                if (minimum ? value < result : value > result)
                    result = value;
            }
            return result;
        }

        private static double SquareRoot(double value)
        {
            if (value < 0)
                throw new ScriptException(ErrorKind.ValueError, "sqrt expects a non-negative number");
            return Math.Sqrt(value);
        }

        private static object Atan2(Vm vm, object[] values)
        {
            CheckArity("atan2", 2, 2, values.Length);
            double y = Number(values[0], "atan2 y must be a number");
            double x = Number(values[1], "atan2 x must be a number");
            return y == 0 && x == 0 ? 0 : Math.Atan2(y, x);
        }

        private static string Format(object value)
        {
            if (value == null) return "None";
            if (value is string) return (string)value;
            if (value is bool) return (bool)value ? "True" : "False";
            if (value is double) return ((double)value).ToString("g17", CultureInfo.InvariantCulture);
            if (value is Table) return "<table>";
            if (value is HostHandle) return "<handle>";
            return "<function>";
        }

        private sealed class Binding
        {
            internal readonly string Name;
            internal object Value;
            internal readonly Binding Outer;

            internal Binding(string name, object value, Binding outer)
            {
                Name = name;
                Value = value;
                Outer = outer;
            }
        }

        private sealed class Closure
        {
            internal readonly Statement Definition;
            internal readonly string Source;
            internal readonly Vm Owner;
            internal readonly object[] Defaults;
            internal readonly Dictionary<string, object> Scope;
            internal Binding Locals;

            internal Closure(Statement definition, string source, Vm owner, object[] defaults)
            {
                Definition = definition;
                Source = source;
                Owner = owner;
                Defaults = defaults;
                Scope = owner.scope;
            }
        }

        private static Binding Lookup(Binding locals, string name)
        {
            while (locals != null && locals.Name != name)
                locals = locals.Outer;
            return locals;
        }

        private void Assign(Binding locals, string name, object value)
        {
            var binding = Lookup(locals, name);
            if (binding == null)
                scope[name] = value;
            else
                binding.Value = value;
        }

        private object Invoke(object function, object[] arguments, string source, int line)
        {
            var native = function as NativeFunction;
            var closure = function as Closure;
            if (closure == null && native == null)
                throw At(WrongType("Can only call a function", function), source, line);
            if (arguments.Length > MaxArguments)
                throw new ScriptException(ErrorKind.RuntimeError, "A call can have at most 32 arguments", source, line);
            if (callDepth == MaxDepth)
                throw new ScriptException(ErrorKind.RuntimeError, "Too many nested calls", source, line);
            ++callDepth;
            try
            {
                if (native != null)
                {
                    try { return Normalize(native(this, arguments)); }
                    catch (ScriptException error)
                    {
                        if (error.Kind != ErrorKind.SyntaxError) throw;
                        throw new ScriptException(ErrorKind.RuntimeError, error.Message, source, line);
                    }
                    catch (OutOfMemoryException) { throw; }
                    catch (Exception error) { throw new ScriptException(ErrorKind.RuntimeError, error.Message, source, line); }
                }
                if (closure.Owner != this)
                    throw new ScriptException(ErrorKind.ValueError, "Function belongs to another VM", source, line);
                var parameters = closure.Definition.Parameters;
                int required = closure.Definition.Required;
                CheckArity(closure.Definition.Name, required, parameters.Count, arguments.Length);
                var locals = closure.Locals;
                for (int i = 0; i < parameters.Count; ++i)
                {
                    object value = i < arguments.Length ? arguments[i] : closure.Defaults[i - required];
                    locals = new Binding(parameters[i], value, locals);
                }
                var previous = scope;
                scope = closure.Scope;
                try { return Execute(closure.Definition.Body, locals, closure.Source, null).Value; }
                finally { scope = previous; }
            }
            finally { --callDepth; }
        }

        private struct Flow
        {
            internal bool Returned;
            internal object Value;
        }

        private static ScriptException At(ScriptException error, string source, int line)
        {
            return error.Line != 0 ? error : new ScriptException(error.Kind, error.Message, source, line);
        }

        private Flow Execute(List<Statement> statements, Binding locals, string source, ScriptException caught)
        {
            if (statements == null)
                return default(Flow);
            foreach (var stmt in statements)
            {
                try
                {
                    Flow flow;
                    switch (stmt.Kind)
                    {
                        case Stmt.Noop:
                            break;
                        case Stmt.Local:
                            locals = new Binding(stmt.Name, Eval(stmt.Value, locals, source), locals);
                            break;
                        case Stmt.Assign:
                            var value = Eval(stmt.Value, locals, source);
                            if (stmt.Target.Kind == Expr.Name)
                                Assign(locals, stmt.Target.Name, value);
                            else
                            {
                                var table = RequireTable(Eval(stmt.Target.Left, locals, source), "Can only index a table");
                                table[Eval(stmt.Target.Right, locals, source)] = value;
                            }
                            break;
                        case Stmt.Delete:
                            var target = stmt.Target;
                            var entries = RequireTable(Eval(target.Left, locals, source), "Can only index a table");
                            entries.Delete(Eval(target.Right, locals, source));
                            break;
                        case Stmt.Call:
                            Eval(stmt.Value, locals, source);
                            break;
                        case Stmt.If:
                            flow = Execute(Truth(Eval(stmt.Value, locals, source)) ? stmt.Body : stmt.Alternate,
                                           locals, source, caught);
                            if (flow.Returned) return flow;
                            break;
                        case Stmt.While:
                            while (Truth(Eval(stmt.Value, locals, source)))
                            {
                                flow = Execute(stmt.Body, locals, source, caught);
                                if (flow.Returned) return flow;
                            }
                            break;
                        case Stmt.Range:
                            double start = Integer(Eval(stmt.Target, locals, source), "range start");
                            double stop = Integer(Eval(stmt.Value, locals, source), "range stop");
                            double step = stmt.Step == null ? 1 : Integer(Eval(stmt.Step, locals, source), "range step");
                            if (step == 0)
                                throw new ScriptException(ErrorKind.ValueError, "Range step cannot be zero");
                            for (double i = start; step > 0 ? i < stop : i > stop; i += step)
                            {
                                flow = ExecuteIteration(stmt, locals, source, caught, i);
                                if (flow.Returned) return flow;
                            }
                            break;
                        case Stmt.ForKeys:
                            var keys = RequireTable(Eval(stmt.Value, locals, source), "Can only iterate over a table").KeySnapshot();
                            for (double i = 0; i < keys.Count; ++i)
                            {
                                flow = ExecuteIteration(stmt, locals, source, caught, keys[i]);
                                if (flow.Returned) return flow;
                            }
                            break;
                        case Stmt.Def:
                            object[] defaults = null;
                            if (stmt.DefaultExpressions != null)
                            {
                                defaults = new object[stmt.DefaultExpressions.Count];
                                for (int i = 0; i < defaults.Length; ++i)
                                    defaults[i] = Eval(stmt.DefaultExpressions[i], locals, source);
                            }
                            var closure = new Closure(stmt, source, this, defaults);
                            if (stmt.Nested)
                                locals = new Binding(stmt.Name, closure, locals);
                            else
                                Assign(locals, stmt.Name, closure);
                            closure.Locals = locals;
                            break;
                        case Stmt.Return:
                            return new Flow { Returned = true, Value = Eval(stmt.Value, locals, source) };
                        case Stmt.Import:
                            scope[stmt.Name] = Import(stmt.Name);
                            break;
                        case Stmt.Raise:
                            if (stmt.Value == null)
                                throw caught;
                            string message = RequireString(Eval(stmt.Value, locals, source), "raise expects a string");
                            throw new ScriptException(ErrorKind.RuntimeError, message);
                        case Stmt.Try:
                            flow = Attempt(stmt, locals, source, caught);
                            if (flow.Returned) return flow;
                            break;
                    }
                }
                catch (ScriptException error)
                {
                    if (error.Line != 0) throw;
                    throw At(error, source, stmt.Line);
                }
            }
            return default(Flow);
        }

        private Flow ExecuteIteration(Statement stmt, Binding locals, string source,
                                      ScriptException caught, object value)
        {
            if (stmt.LocalLoopVariable)
                locals = new Binding(stmt.Name, value, locals);
            else
                scope[stmt.Name] = value;
            return Execute(stmt.Body, locals, source, caught);
        }

        private Flow Attempt(Statement stmt, Binding locals, string source, ScriptException outer)
        {
            Flow outcome = default(Flow);
            ScriptException pending = null;
            try
            {
                try { outcome = Execute(stmt.Body, locals, source, outer); }
                catch (ScriptException error)
                {
                    pending = error;
                    foreach (var handler in stmt.Handlers)
                    {
                        if (handler.Kind.HasValue && handler.Kind.Value != error.Kind)
                            continue;
                        var scope = handler.Name == null ? locals : new Binding(handler.Name, error.Message, locals);
                        outcome = Execute(handler.Body, scope, source, error);
                        pending = null;
                        break;
                    }
                }
            }
            catch (ScriptException error) { pending = error; }
            var cleanup = Execute(stmt.Alternate, locals, source, outer);
            if (cleanup.Returned) return cleanup;
            if (pending != null) throw pending;
            return outcome;
        }

        private object Eval(Expression expr, Binding locals, string source)
        {
            if (expr == null) return null;
            try
            {
                switch (expr.Kind)
                {
                    case Expr.Literal: return expr.Value;
                    case Expr.Name:
                        var name = Lookup(locals, expr.Name);
                        if (name != null) return name.Value;
                        object global;
                        if (scope.TryGetValue(expr.Name, out global) || hostGlobals.TryGetValue(expr.Name, out global))
                            return global;
                        throw new ScriptException(ErrorKind.NameError, "Undefined name '" + expr.Name + "'");
                    case Expr.Table:
                        var table = new Table();
                        for (int i = 0; i < expr.Items.Count; ++i)
                            table[i] = Eval(expr.Items[i], locals, source);
                        return table;
                    case Expr.Index:
                        var entries = RequireTable(Eval(expr.Left, locals, source), "Can only index a table");
                        return entries[Eval(expr.Right, locals, source)];
                    case Expr.Call:
                        var function = Eval(expr.Left, locals, source);
                        var args = new object[expr.Items.Count];
                        for (int i = 0; i < args.Length; ++i)
                            args[i] = Eval(expr.Items[i], locals, source);
                        return Invoke(function, args, source, expr.Line);
                    case Expr.Unary:
                        var operand = Eval(expr.Left, locals, source);
                        return expr.Operator == "not" ? (object)!Truth(operand) : -Number(operand, "Unary '-' expects a number");
                    default:
                        return Binary(expr, locals, source);
                }
            }
            catch (ScriptException error)
            {
                if (error.Line != 0) throw;
                throw At(error, source, expr.Line);
            }
        }

        private object Binary(Expression expr, Binding locals, string source)
        {
            object left = Eval(expr.Left, locals, source);
            string op = expr.Operator;
            if (op == "and" && !Truth(left) || op == "or" && Truth(left)) return left;
            object right = Eval(expr.Right, locals, source);
            switch (op)
            {
                case "and": case "or": return right;
                case "==": return Equal(left, right);
                case "!=": return !Equal(left, right);
                case "in": return RequireTable(right, "Right operand of 'in' must be a table").Contains(left);
                case "not in": return !RequireTable(right, "Right operand of 'not in' must be a table").Contains(left);
            }
            if (op == "+" && left is string && right is string)
                return (string)left + (string)right;
            if (!(left is double) || !(right is double))
                throw new ScriptException(ErrorKind.TypeError,
                    "Operator '" + op + "' cannot use " + TypeName(left) + " and " + TypeName(right));
            double a = (double)left, b = (double)right;
            switch (op)
            {
                case "<": return a < b;
                case "<=": return a <= b;
                case ">": return a > b;
                case ">=": return a >= b;
                case "+": return Finite(a + b);
                case "-": return Finite(a - b);
                case "*": return Finite(a * b);
            }
            if (b == 0) throw new ScriptException(ErrorKind.ZeroDivisionError, op == "/" ? "Division by zero" : "Remainder by zero");
            if (op == "/") return Finite(a / b);
            double remainder = a % b;
            if (remainder != 0 && (remainder < 0) != (b < 0)) remainder += b;
            return remainder;
        }

        private static bool Equal(object left, object right)
        {
            var handle = left as HostHandle;
            if (handle != null)
                return right is HostHandle && ReferenceEquals(handle.Value, ((HostHandle)right).Value);
            return Equals(left, right);
        }

        private enum Expr { Literal, Name, Table, Index, Call, Unary, Binary }
        private enum Stmt { Local, Assign, Delete, Call, If, While, Range, ForKeys, Def, Return, Raise, Try, Import, Noop }

        private sealed class Expression
        {
            internal Expr Kind;
            internal int Line;
            internal object Value;
            internal string Name, Operator;
            internal Expression Left, Right;
            internal List<Expression> Items;
            internal int Depth;
        }

        private sealed class Statement
        {
            internal Stmt Kind;
            internal int Line;
            internal string Name;
            internal bool Nested, LocalLoopVariable;
            internal Expression Target, Value, Step;
            internal List<string> Parameters;
            internal int Required;
            internal List<Expression> DefaultExpressions;
            internal List<Statement> Body, Alternate;
            internal List<Handler> Handlers;
        }

        private sealed class Handler
        {
            internal ErrorKind? Kind;
            internal string Name;
            internal List<Statement> Body;
        }

        private enum TokenKind { Word, Number, String, Symbol, Line, Indent, Dedent, End }

        private struct Token
        {
            internal TokenKind Kind;
            internal string Text;
            internal int Line;

            internal Token(TokenKind kind, string text, int line)
            {
                Kind = kind;
                Text = text;
                Line = line;
            }
        }

        private sealed class Parser
        {
            private static readonly HashSet<string> Keywords = new HashSet<string>(StringComparer.Ordinal)
            {
                "None", "none", "True", "true", "False", "false", "local", "def", "return",
                "if", "else", "while", "for", "in", "del", "try", "except", "finally",
                "raise", "as", "and", "or", "not", "using", "noop"
            };
            private readonly string name;
            private readonly List<Token> tokens = new List<Token>();
            private int position, blockDepth, handlerDepth;
            private Token Current { get { return tokens[position]; } }

            internal Parser(string source, string name)
            {
                this.name = name;
                Scan(source.Replace("\r\n", "\n").Replace('\r', '\n').Split('\n'));
            }

            private ScriptException Syntax(int line, string message)
            {
                return new ScriptException(ErrorKind.SyntaxError, message, name, line);
            }

            private static bool Letter(char c)
            {
                return c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z' || c == '_';
            }

            private static bool Digit(char c) { return c >= '0' && c <= '9'; }

            private void Scan(string[] lines)
            {
                var indents = new List<int> { 0 };
                for (int row = 0; row < lines.Length; ++row)
                {
                    int line = row + 1;
                    string text = lines[row];
                    int column = 0;
                    while (column < text.Length && text[column] == ' ') ++column;
                    if (column == text.Length) continue;
                    if (text[column] == '\t') throw Syntax(line, "Tab in indentation. Use spaces");
                    if (text[column] == '#') continue;
                    if (column > indents[indents.Count - 1])
                    {
                        if (indents.Count == MaxDepth) throw Syntax(line, "Blocks are nested too deeply");
                        indents.Add(column);
                        tokens.Add(new Token(TokenKind.Indent, "", line));
                    }
                    else
                    {
                        while (column < indents[indents.Count - 1])
                        {
                            indents.RemoveAt(indents.Count - 1);
                            tokens.Add(new Token(TokenKind.Dedent, "", line));
                        }
                        if (column != indents[indents.Count - 1])
                            throw Syntax(line, "Indentation does not match an outer block");
                    }
                    ScanLine(text, column, line);
                    tokens.Add(new Token(TokenKind.Line, "", line));
                }
                for (int i = 1; i < indents.Count; ++i)
                    tokens.Add(new Token(TokenKind.Dedent, "", lines.Length));
                tokens.Add(new Token(TokenKind.End, "", lines.Length));
            }

            private void ScanLine(string text, int column, int line)
            {
                while (column < text.Length)
                {
                    int start = column;
                    char c = text[column++];
                    if (c == '#') break;
                    if (c == ' ' || c == '\t') continue;
                    if (Letter(c))
                    {
                        while (column < text.Length && (Letter(text[column]) || Digit(text[column]))) ++column;
                        tokens.Add(new Token(TokenKind.Word, text.Substring(start, column - start), line));
                    }
                    else if (Digit(c))
                    {
                        while (column < text.Length && Digit(text[column])) ++column;
                        if (column + 1 < text.Length && text[column] == '.' && Digit(text[column + 1]))
                        {
                            ++column;
                            while (column < text.Length && Digit(text[column])) ++column;
                        }
                        tokens.Add(new Token(TokenKind.Number, text.Substring(start, column - start), line));
                    }
                    else if (c == '\'' || c == '"')
                    {
                        string value = ReadString(text, c, ref column, line);
                        tokens.Add(new Token(TokenKind.String, value, line));
                    }
                    else
                    {
                        if ("()[]:,.+-*/%=!<>".IndexOf(c) < 0)
                            throw Syntax(line, "Unexpected character " + Quote(text.Substring(start, CodePointWidth(text, start))));
                        if ("=!<>".IndexOf(c) >= 0 && column < text.Length && text[column] == '=')
                            ++column;
                        else if (c == '!')
                            throw Syntax(line, "Use '!=' for inequality");
                        tokens.Add(new Token(TokenKind.Symbol, text.Substring(start, column - start), line));
                    }
                }
            }

            private string ReadString(string text, char quote, ref int column, int line)
            {
                var value = new StringBuilder();
                while (column < text.Length)
                {
                    char c = text[column++];
                    if (c == quote) return value.ToString();
                    if (c == '\\')
                    {
                        if (column == text.Length) break;
                        c = text[column++];
                        switch (c)
                        {
                            case 'n': c = '\n'; break;
                            case 'r': c = '\r'; break;
                            case 't': c = '\t'; break;
                            case '\'': case '"': case '\\': break;
                            default:
                                throw Syntax(line, "Unknown string escape for " +
                                    Quote(text.Substring(column - 1, CodePointWidth(text, column - 1))));
                        }
                    }
                    value.Append(c);
                }
                throw Syntax(line, "Unterminated string");
            }

            private bool Match(string token)
            {
                if ((Current.Kind != TokenKind.Word && Current.Kind != TokenKind.Symbol) || Current.Text != token)
                    return false;
                ++position;
                return true;
            }

            private ScriptException Expected(Token token, string message)
            {
                string found;
                switch (token.Kind)
                {
                    case TokenKind.Line: found = "end of line"; break;
                    case TokenKind.End: found = "end of input"; break;
                    case TokenKind.Indent: found = "an indented line"; break;
                    case TokenKind.Dedent: found = "the end of the block"; break;
                    case TokenKind.String: found = "a string literal"; break;
                    default: found = Quote(token.Text); break;
                }
                return Syntax(token.Line, message + ", found " + found);
            }

            private void Expect(string token, string message = null)
            {
                if (!Match(token)) throw Expected(Current, message ?? ("Expected " + Quote(token)));
            }

            private void Expect(TokenKind kind, string message)
            {
                if (Current.Kind != kind) throw Expected(Current, message);
                ++position;
            }

            private string ReadName(string message)
            {
                var token = Current;
                if (token.Kind != TokenKind.Word || Keywords.Contains(token.Text))
                    throw Expected(token, message);
                ++position;
                return token.Text;
            }

            internal List<Statement> Parse()
            {
                var statements = Statements();
                Expect(TokenKind.End, "Unexpected end of block");
                return statements;
            }

            private List<Statement> Statements()
            {
                var statements = new List<Statement>();
                while (Current.Kind != TokenKind.End && Current.Kind != TokenKind.Dedent)
                    statements.Add(ParseStatement());
                return statements;
            }

            private List<Statement> Block()
            {
                Expect(":", "Expected ':' after the block header");
                Expect(TokenKind.Line, "Expected a new line after ':'");
                Expect(TokenKind.Indent, "Expected an indented block");
                ++blockDepth;
                var body = Statements();
                --blockDepth;
                Expect(TokenKind.Dedent, "Expected end of block");
                return body;
            }

            private Statement ParseStatement()
            {
                if (Current.Kind == TokenKind.Indent)
                    throw Syntax(Current.Line, "Unexpected indentation");
                var stmt = new Statement { Line = Current.Line };
                if (Match("if"))
                {
                    stmt.Kind = Stmt.If;
                    stmt.Value = ParseExpression();
                    stmt.Body = Block();
                    if (Match("else")) stmt.Alternate = Block();
                    return stmt;
                }
                if (Match("while"))
                {
                    stmt.Kind = Stmt.While;
                    stmt.Value = ParseExpression();
                    stmt.Body = Block();
                    return stmt;
                }
                if (Match("for"))
                {
                    stmt.LocalLoopVariable = Match("local");
                    stmt.Name = ReadName("Expected a loop variable");
                    Expect("in", "Expected 'in' after the loop variable");
                    if (Current.Kind == TokenKind.Word && Current.Text == "range" &&
                        tokens[position + 1].Kind == TokenKind.Symbol && tokens[position + 1].Text == "(")
                    {
                        stmt.Kind = Stmt.Range;
                        Expect("range");
                        Expect("(");
                        stmt.Target = ParseExpression();
                        Expect(",", "Expected a comma between range bounds");
                        stmt.Value = ParseExpression();
                        if (Match(",")) stmt.Step = ParseExpression();
                        Expect(")", "Expected ')' after the range arguments");
                    }
                    else
                    {
                        stmt.Kind = Stmt.ForKeys;
                        stmt.Value = ParseExpression();
                    }
                    stmt.Body = Block();
                    return stmt;
                }
                if (Match("def")) return Definition(stmt);
                if (Match("try")) return ProtectedBlock(stmt);
                if (Match("local"))
                {
                    stmt.Kind = Stmt.Local;
                    stmt.Name = ReadName("Expected a local name");
                    Expect("=", "Expected '=' after the local name");
                    stmt.Value = ParseExpression();
                }
                else if (Match("using"))
                {
                    stmt.Kind = Stmt.Import;
                    stmt.Name = ReadName("Expected a module name after using");
                }
                else if (Match("noop"))
                {
                    stmt.Kind = Stmt.Noop;
                }
                else if (Match("return"))
                {
                    stmt.Kind = Stmt.Return;
                    if (Current.Kind != TokenKind.Line) stmt.Value = ParseExpression();
                }
                else if (Match("raise"))
                {
                    stmt.Kind = Stmt.Raise;
                    if (Current.Kind != TokenKind.Line) stmt.Value = ParseExpression();
                    else if (handlerDepth == 0) throw Syntax(stmt.Line, "Bare raise needs an except block");
                }
                else if (Match("del"))
                {
                    stmt.Kind = Stmt.Delete;
                    stmt.Target = ParseExpression();
                    if (stmt.Target.Kind != Expr.Index)
                        throw Syntax(stmt.Line, "Expected a table entry after del");
                }
                else
                {
                    var expression = ParseExpression();
                    if (Match("="))
                    {
                        if (expression.Kind != Expr.Name && expression.Kind != Expr.Index)
                            throw Syntax(stmt.Line, "Expected a name or table entry before =");
                        stmt.Kind = Stmt.Assign;
                        stmt.Target = expression;
                        stmt.Value = ParseExpression();
                    }
                    else
                    {
                        if (expression.Kind != Expr.Call)
                            throw Syntax(stmt.Line, "An expression used as a statement must be a function call");
                        stmt.Kind = Stmt.Call;
                        stmt.Value = expression;
                    }
                }
                Expect(TokenKind.Line, "Expected end of line");
                return stmt;
            }

            private Statement Definition(Statement stmt)
            {
                stmt.Kind = Stmt.Def;
                stmt.Nested = blockDepth > 0;
                stmt.Name = ReadName("Expected a function name");
                stmt.Parameters = new List<string>();
                Expect("(", "Expected '(' after the function name");
                if (!Match(")"))
                {
                    for (;;)
                    {
                        int line = Current.Line;
                        if (stmt.Parameters.Count == MaxArguments)
                            throw Syntax(line, "A function can have at most 32 parameters");
                        string parameter = ReadName("Expected a parameter name");
                        if (stmt.Parameters.Contains(parameter))
                            throw Syntax(line, "Duplicate parameter " + Quote(parameter));
                        stmt.Parameters.Add(parameter);
                        if (Match("="))
                        {
                            if (stmt.DefaultExpressions == null)
                                stmt.DefaultExpressions = new List<Expression>();
                            stmt.DefaultExpressions.Add(ParseExpression());
                        }
                        else
                        {
                            if (stmt.DefaultExpressions != null)
                                throw Syntax(line, "Required parameter " + Quote(parameter) +
                                    " follows a parameter with a default");
                            ++stmt.Required;
                        }
                        if (!Match(",")) { Expect(")", "Expected ',' or ')' after a parameter"); break; }
                        if (Match(")")) break;
                    }
                }
                int outer = handlerDepth;
                handlerDepth = 0;
                stmt.Body = Block();
                handlerDepth = outer;
                return stmt;
            }

            private Statement ProtectedBlock(Statement stmt)
            {
                stmt.Kind = Stmt.Try;
                stmt.Body = Block();
                stmt.Handlers = new List<Handler>();
                bool catchesAll = false;
                while (Match("except"))
                {
                    if (catchesAll) throw Syntax(Current.Line, "A bare except must come last");
                    var handler = new Handler();
                    catchesAll = Current.Kind == TokenKind.Symbol && Current.Text == ":";
                    if (!catchesAll)
                    {
                        int line = Current.Line;
                        var kind = ReadName("Expected an exception kind");
                        ErrorKind error;
                        if (!Enum.TryParse(kind, out error) || error.ToString() != kind)
                            throw Syntax(line, "Unknown exception kind " + Quote(kind));
                        handler.Kind = error;
                        if (Match("as")) handler.Name = ReadName("Expected an error variable");
                    }
                    ++handlerDepth;
                    handler.Body = Block();
                    --handlerDepth;
                    stmt.Handlers.Add(handler);
                }
                if (Match("finally")) stmt.Alternate = Block();
                if (stmt.Handlers.Count == 0 && stmt.Alternate == null)
                    throw Syntax(stmt.Line, "try needs except or finally");
                return stmt;
            }

            private static int Precedence(Token token)
            {
                if (token.Kind != TokenKind.Word && token.Kind != TokenKind.Symbol) return 0;
                switch (token.Text)
                {
                    case "or": return 1;
                    case "and": return 2;
                    case "==": case "!=": case "<": case "<=": case ">": case ">=":
                    case "in": case "not": return 4;
                    case "+": case "-": return 5;
                    case "*": case "/": case "%": return 6;
                    default: return 0;
                }
            }

            private Expression ParseExpression(int minimum = 1, int depth = 0)
            {
                if (depth == MaxDepth) throw Syntax(Current.Line, "Expression is nested too deeply");
                var token = Current;
                Expression left;
                if (Match("-") || minimum <= 3 && Match("not"))
                {
                    left = CheckDepth(new Expression { Kind = Expr.Unary, Line = token.Line, Operator = token.Text,
                        Left = ParseExpression(token.Text == "not" ? 3 : 7, depth + 1) });
                }
                else left = Postfix(depth);
                int precedence;
                while ((precedence = Precedence(Current)) >= minimum)
                {
                    token = Current;
                    ++position;
                    string op = token.Text;
                    if (op == "not") { Expect("in", "Expected 'in' after 'not' in a comparison"); op = "not in"; }
                    var right = ParseExpression(precedence + 1, depth + 1);
                    left = CheckDepth(new Expression { Kind = Expr.Binary, Line = token.Line,
                        Operator = op, Left = left, Right = right });
                    if (precedence == 4 && Precedence(Current) == 4)
                        throw Syntax(Current.Line, "Join comparisons with and");
                }
                return left;
            }

            private Expression Postfix(int depth)
            {
                var expr = Primary(depth);
                for (;;)
                {
                    int line = Current.Line;
                    if (Match("("))
                        expr = new Expression { Kind = Expr.Call, Line = line, Left = expr, Items = Items(")", depth, MaxArguments) };
                    else if (Match("["))
                    {
                        var key = ParseExpression(1, depth + 1);
                        Expect("]", "Expected ']' after the table key");
                        expr = new Expression { Kind = Expr.Index, Line = line, Left = expr, Right = key };
                    }
                    else if (Match("."))
                        expr = new Expression { Kind = Expr.Index, Line = line, Left = expr,
                            Right = new Expression { Kind = Expr.Literal, Line = line,
                                Value = ReadName("Expected a field name") } };
                    else return expr;
                    CheckDepth(expr);
                }
            }

            private List<Expression> Items(string closing, int depth, int maximum)
            {
                var items = new List<Expression>();
                if (Match(closing)) return items;
                for (;;)
                {
                    if (items.Count == maximum) throw Syntax(Current.Line, "A call can have at most 32 arguments");
                    items.Add(ParseExpression(1, depth + 1));
                    if (!Match(","))
                    {
                        Expect(closing, closing == ")" ? "Expected ',' or ')' after an argument" :
                            "Expected ',' or ']' after a table element");
                        return items;
                    }
                    if (Match(closing)) return items;
                }
            }

            private Expression Primary(int depth)
            {
                var token = Current;
                if (Match("("))
                {
                    var expr = ParseExpression(1, depth + 1);
                    Expect(")", "Expected ')' after the expression");
                    return expr;
                }
                if (Match("["))
                    return CheckDepth(new Expression { Kind = Expr.Table, Line = token.Line,
                        Items = Items("]", depth, int.MaxValue) });
                var literal = new Expression { Kind = Expr.Literal, Line = token.Line };
                if (token.Kind == TokenKind.String)
                    literal.Value = token.Text;
                else if (token.Kind == TokenKind.Number)
                {
                    double number = 0, place = 1;
                    bool fraction = false;
                    foreach (char digit in token.Text)
                    {
                        if (digit == '.') { fraction = true; continue; }
                        if (fraction) { place *= 0.1; number += (digit - '0') * place; }
                        else
                        {
                            if (number >= double.MaxValue / 10)
                                throw new ScriptException(ErrorKind.ValueError, "Number is too large", name, token.Line);
                            number = number * 10 + (digit - '0');
                        }
                    }
                    literal.Value = number;
                }
                else if (token.Kind == TokenKind.Word)
                {
                    switch (token.Text)
                    {
                        case "None": case "none": break;
                        case "True": case "true": literal.Value = true; break;
                        case "False": case "false": literal.Value = false; break;
                        default:
                            return new Expression { Kind = Expr.Name, Line = token.Line,
                                Name = ReadName("Expected an expression") };
                    }
                }
                else throw Expected(token, "Expected an expression");
                ++position;
                return literal;
            }

            private Expression CheckDepth(Expression expr)
            {
                int depth = 0;
                if (expr.Left != null) depth = expr.Left.Depth + 1;
                if (expr.Right != null) depth = Math.Max(depth, expr.Right.Depth + 1);
                if (expr.Items != null)
                    foreach (var item in expr.Items)
                        depth = Math.Max(depth, item.Depth + 1);
                if (depth >= MaxDepth) throw Syntax(expr.Line, "Expression is nested too deeply");
                expr.Depth = depth;
                return expr;
            }
        }
    }
}
