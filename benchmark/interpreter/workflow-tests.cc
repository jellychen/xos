/**
 * @file workflow-tests.cc
 * @brief Exercises loading scripts and working with mutable and constructed objects from C++.
 */

#include <components/interpreter/interpreter.h>

#include <filesystem>
#include <fstream>
#include <random>
#include <stdexcept>

namespace XOS::Interpreter::Test {
namespace {

namespace fs = std::filesystem;

/**
 * @brief Owns a private directory for scripts created by the workflow test.
 */
class ScriptFixture final {
public:

    /**
     * @brief Create a unique directory under the test runner's temporary directory.
     */
    ScriptFixture() {
        std::random_device entropy;
        root_ = fs::temp_directory_path() / ("interpreter-scripts-" + std::to_string(entropy()) +
                                             "-" + std::to_string(entropy()));
        if (!fs::create_directory(root_)) {
            throw std::runtime_error("could not create script fixture directory");
        }
    }

    /**
     * @brief Clean up the files owned by this test.
     */
    ~ScriptFixture() {
        std::error_code ignored;
        fs::remove_all(root_, ignored);
    }

    /**
     * @brief Write a script for the host to load through its native path.
     * @param name Filename inside the fixture directory.
     * @param source UTF-8 source bytes.
     * @return Full path to the fixture file.
     */
    fs::path Write(const fs::path& name, std::string_view source) const {
        const auto    path = root_ / name;
        std::ofstream file(path, std::ios::binary);
        file.write(source.data(), static_cast<std::streamsize>(source.size()));
        file.close();
        if (!file) {
            throw std::runtime_error("could not write script fixture");
        }
        return path;
    }

private:

    /**
     * @brief Directory exclusively created for this test instance.
     */
    fs::path root_;
};

/**
 * @brief Report a failed workflow assertion.
 * @param condition Expected invariant.
 * @param message Diagnostic for the test runner.
 */
void Check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Verify file loading, typed completion values and source-location diagnostics.
 * @param js Interpreter on which to execute the fixtures.
 */
void CheckFiles(Interpreter& js) {
    /**
     * @brief A native path with non-ASCII characters and a script with persistent state.
     */
    ScriptFixture fixture;
    const auto    script = fixture.Write(u8"\u811a\u672c.js", R"JS(
        globalThis.fileRuns = (globalThis.fileRuns ?? 0) + 1;
        globalThis.twice = value => value * 2;
        globalThis.fileRuns;
    )JS");
    js.RunFile(script);
    Check(
        js.Call<int>("twice", 21) == 42 && js.EvaluateFile<int>(script) == 2,
        "file execution lost state or the typed result");

    const auto empty = fixture.Write("empty.js", "");
    Check(js.EvaluateFile(empty).GetType() == Val::Type::NULL_VALUE, "empty script was rejected");
    const auto broken = fixture.Write("broken.js", "\nthrow new Error('file failure');\n");
    try {
        js.RunFile(broken);
        throw std::logic_error("throwing script succeeded");
    } catch (const std::runtime_error& error) {
        const std::string_view text(error.what());
        Check(
            text.find("broken.js:2") != text.npos && text.find("file failure") != text.npos,
            "script error lost its file name or line");
    }
    for (const auto& path : {script.parent_path(), script.parent_path() / "missing.js"}) {
        try {
            js.RunFile(path);
            throw std::logic_error("invalid script path succeeded");
        } catch (const fs::filesystem_error&) {
        }
    }
}

/**
 * @brief Verify assignment, object identity and constructor semantics.
 * @param js Interpreter used to exercise the normal host API.
 */
void CheckObjects(Interpreter& js) {
    /**
     * @brief Writable object with a native method and a retained child object.
     */
    auto state  = js.NewObject({
        {"width",                         640},
        {"twice", [](int n) { return n * 2; }}
    });
    auto parent = js.NewObject({
        {"state", state}
    });
    js.Set("parent", parent).Bind("constant", 3);
    js.Run(R"JS(
        globalThis.Box = class { constructor(value) { this.value = value; } };
        Object.defineProperty(parent.state, 'setWidth', {
            set(value) { this.width = value + 1; },
        });
        Reflect.set = () => false;
    )JS");
    state.Set("setWidth", 799).Set("label", "panel");
    Check(
        state.CallMethod<int>("twice", 21) == 42 &&
            js.Evaluate<bool>("parent.state.width === 800 && parent.state.label === 'panel'"),
        "assignment did not preserve setter or object identity semantics");

    const auto direct   = js.New("Box", state);
    const auto retained = js.Get<Object>("Box").New(parent);
    js.Set("direct", direct).Set("retained", retained);
    Check(
        js.Evaluate<bool>(
            "direct instanceof Box && direct.value === parent.state && retained.value === parent"),
        "construction lost its prototype or argument identity");

    try {
        js.Set("constant", 4);
        throw std::logic_error("read-only global assignment succeeded");
    } catch (const std::runtime_error&) {
        Check(js.Get<int>("constant") == 3, "assignment changed a binding declared read-only");
    }
    auto proxy = js.Evaluate<Object>("new Proxy({}, {set() { return false; }})");
    try {
        proxy.Set("x", 1);
        throw std::logic_error("rejected proxy assignment succeeded");
    } catch (const std::runtime_error&) {
    }
    try {
        static_cast<void>(js.Get<Object>("twice").New(2));
        throw std::logic_error("an arrow function was treated as a constructor");
    } catch (const std::runtime_error& error) {
        Check(
            std::string_view(error.what()).find("not a constructor") != std::string_view::npos,
            "non-constructor failed with an unrelated error");
    }
}

/**
 * @brief Check repeated script execution, reentrancy and fast paths with observable JS behavior.
 */
void CheckRepeatedExecution() {
    Interpreter js;
    js.Set("tick", 0);
    js.Bind("nested", [&] { return js.Evaluate<int>("++tick", "inner.js"); });
    for (int i = 1; i <= 4; ++i) {
        Check(
            js.Evaluate<int>("nested() + tick", "outer.js") == i * 2,
            "nested evaluation replaced an executing script");
    }
    for (int i = 5; i <= 8; ++i) {
        Check(js.Evaluate<int>("++tick", "counter.js") == i, "repeated script lost state");
    }
    Check(
        js.Evaluate<bool>(R"JS(
        (() => {
            function append(text, part) {
                var before, i;
                for (i = 0; i < 18000; i++) {
                    if (i === 12000) before = text;
                    text += part;
                }
                return before === part.repeat(12000) && text === part.repeat(18000);
            }
            if (!append('', 'a') || !append('', '中') || !append('', '😀')) return false;
            var value = 'a', saved, i;
            for (i = 0; i < 14000; ++i) {
                if (i === 9000) saved = value;
                value += 'x';
            }
            if (saved !== 'a' + 'x'.repeat(9000) || value !== 'a' + 'x'.repeat(14000))
                return false;
            for (i = -2; i < 140; ++i) {
                const key = String(i);
                if (key !== JSON.stringify(i) || i.toString() !== key ||
                    (i + '') !== key || parseInt(i.toString(16), 16) !== i) return false;
            }
            function count(bound) {
                var sum = 0, idx;
                for (idx = 0; idx < bound; idx++) sum += idx;
                return sum;
            }
            var calls = 0;
            if (count(10) !== 45 || count(2.5) !== 3 ||
                count({valueOf() { calls++; return 4; }}) !== 6 || calls !== 5) return false;
            const item = {}, stack = [1, item];
            if (stack.pop() !== item || stack.pop() !== 1 || stack.pop() !== undefined)
                return false;
            const record = {length: 1};
            if (Array.prototype.push.call(record, item, 17) !== 3 ||
                record[1] !== item || record[2] !== 17 || record.length !== 3) return false;
            try {
                Array.prototype.push.call({length: Number.MAX_SAFE_INTEGER}, 1);
                return false;
            } catch (error) {
                if (!(error instanceof TypeError)) return false;
            }
            const sparse = Array(6);
            sparse.push(9);
            if (sparse.pop() !== 9 || sparse.length !== 6 || 0 in sparse) return false;
            Object.setPrototypeOf(sparse, Object.create(Array.prototype, {5: {value: 42}}));
            return sparse.pop() === 42 && sparse.length === 5;
        })()
    )JS"),
        "string, numeric, loop or array optimizations changed observable results");
    for (const auto* name : {"one.js", "one.js", "two.js"}) {
        try {
            js.Run("throw new Error('location')", name);
            throw std::logic_error("throwing script completed");
        } catch (const std::runtime_error& error) {
            Check(
                std::string_view(error.what()).find(name) != std::string_view::npos,
                "repeated source used the wrong filename");
        }
    }
    Check(
        js.Evaluate<bool>(R"JS(
        (() => {
            for (const s of ['', 'a', 'abc', '中文', '\0x', '😀a', '美'.slice(0)]) {
                for (const count of [0, 1, 2, 3, 7, 1001]) {
                    if (s.repeat(count) !== Array(count + 1).join(s)) return false;
                }
            }
            const a = new Array(8).fill(7, 0, 5);
            if (a.length !== 8 || a[4] !== 7 || 5 in a) return false;
            const obj = {};
            const b = new Array(4).fill(obj);
            if (!b.every(v => v === obj)) return false;
            const c = new Array(3);
            const stop = { valueOf() { c.length = 1; return 3; } };
            c.fill(4, 0, stop);
            if (c.length !== 3 || c[2] !== 4) return false;
            let calls = 0;
            const proto = Object.create(Array.prototype, {
                '0': {set(v) { calls += v; }}
            });
            const d = Object.setPrototypeOf(new Array(3), proto).fill(2);
            return calls === 2 && d[1] === 2 && !(Object.hasOwn(d, '0'));
        })()
    )JS"),
        "repeat or fill changed string, hole, prototype or conversion semantics");
}

/**
 * @brief Verify binary scripts, retained code, execution failure and unsupported backends.
 */
void CheckBytecode() {
    /**
     * @brief One context and the three outputs whose contents must survive rejected operations.
     */
    Interpreter           js;
    Bytecode              bytes;
    std::optional<Object> program;
    Value                 result;
    if (!js.SupportsBytecode()) {
        Check(js.GetBackend() == Backend::V8, "QuickJS did not advertise bytecode support");
        Check(
            js.CompileBytecode("invalid source!", bytes) == SystemSupport::UNSUPPORTED &&
                js.CompileBytecodeFile("missing.js", bytes) == SystemSupport::UNSUPPORTED &&
                js.LoadBytecode(bytes, program) == SystemSupport::UNSUPPORTED &&
                js.LoadBytecodeFile("missing.qjbc", program) == SystemSupport::UNSUPPORTED &&
                js.RunBytecode(bytes) == SystemSupport::UNSUPPORTED &&
                js.RunBytecodeFile("missing.qjbc") == SystemSupport::UNSUPPORTED && !program &&
                bytes.empty(),
            "V8 did not decline QuickJS bytecode");
        return;
    }
    Check(js.GetBackend() == Backend::QUICKJS, "unexpected backend");
    ScriptFixture fixture;
    const auto    source = fixture.Write(u8"测试.js", R"JS(
        globalThis.calls = (globalThis.calls ?? 0) + 1;
        Promise.resolve().then(() => globalThis.finished = true);
        add(START, calls);
    )JS");
    Check(
        js.CompileBytecodeFile(source, bytes) == SystemSupport::SUPPORTED && !bytes.empty(),
        "compilation did not produce code");

    /**
     * @brief Write the exact binary bytes, including any embedded zero values.
     */
    const auto binary =
        fixture.Write(u8"测试.qjbc", {reinterpret_cast<const char*>(bytes.data()), bytes.size()});
    js.Bind("START", 40).Bind("add", [](int a, int b) { return a + b; });
    Check(
        js.LoadBytecode(bytes, program) == SystemSupport::SUPPORTED && program &&
            js.Evaluate<bool>("typeof calls === 'undefined'"),
        "compilation or loading ran code");
    Check(
        js.RunBytecode(bytes, &result) == SystemSupport::SUPPORTED && result.As<int>() == 41 &&
            js.Get<bool>("finished"),
        "memory execution or its microtask checkpoint failed");
    bytes.clear();
    bytes.shrink_to_fit();
    js.CollectGarbage();
    Check(
        program->Call<int>() == 42 && program->Call<int>() == 43,
        "retained script lost its bytes or global environment");
    Check(
        js.LoadBytecodeFile(binary, program) == SystemSupport::SUPPORTED &&
            program->Call<int>() == 44 &&
            js.RunBytecodeFile(binary, &result) == SystemSupport::SUPPORTED &&
            result.As<int>() == 45,
        "file execution did not reuse the context");
    Check(
        js.CompileBytecode("throw new Error('bad code')", bytes, "origin.js") ==
            SystemSupport::SUPPORTED,
        "failed to compile throwing script");
    try {
        static_cast<void>(js.RunBytecode(bytes));
        throw std::logic_error("bytecode error did not escape");
    } catch (const std::runtime_error& error) {
        Check(
            std::string_view(error.what()).find("origin.js") != std::string_view::npos,
            "bytecode lost its source name");
    }
    bytes.pop_back();
    try {
        static_cast<void>(js.LoadBytecode(bytes, program));
        throw std::logic_error("truncated bytecode loaded");
    } catch (const std::runtime_error&) {
        Check(program->Call<int>() == 46, "failed load replaced the last good program");
    }
    program.reset();
    js.CollectGarbage();
    Check(js.GetMemoryStats().retained_object_handles_ == 0, "loaded code leaked a handle");
}

/**
 * @brief Verify fast paths against observable conversion, iteration and ownership rules.
 */
void CheckEngineSemantics() {
    /**
     * @brief Preserve the ordering of the selected upstream engine. QuickJS-NG 0.15.1
     * converts the property key before evaluating the right side. V8 converts it after.
     */
    Interpreter js;
    js.Bind("keyOrder", js.GetBackend() == Backend::QUICKJS ? "key,rhs,7" : "rhs,key,7");
    Check(
        js.Evaluate<bool>(R"JS(
        (() => {
            'use strict';
            const events = [];
            const key = { [Symbol.toPrimitive]() { events.push('key'); return 'p'; } };
            const receiver = Object.create({
                set p(value) { events.push(value); }
            });
            receiver[key] = (events.push('rhs'), 7);
            if (events.join() !== keyOrder || Object.hasOwn(receiver, 'p')) return false;
            receiver.p = 8;
            if (events.pop() !== 8 || Object.hasOwn(receiver, 'p')) return false;
            const plain = {};
            plain.a = 1;
            plain.b = 2;
            if (Object.keys(plain).join() !== 'a,b') return false;
            Object.preventExtensions(plain);
            try { plain.c = 3; return false; } catch (e) {
                if (!(e instanceof TypeError)) return false;
            }
            const array = [1, 2, 3];
            const iterator = array.values();
            if (iterator.next().value !== 1) return false;
            array.length = 1;
            array.length = 4;
            Object.setPrototypeOf(array, Object.create(Array.prototype, {
                1: { get() { return 42; } }
            }));
            if (iterator.next().value !== 42 || iterator.next().value !== undefined) return false;
            Object.defineProperty(array, '3', {value: 9, configurable: false});
            try { array.length = 1; return false; } catch (e) {
                if (!(e instanceof TypeError) || array.length !== 4) return false;
            }
            const frozen = Object.freeze([]);
            try { frozen.length = 1; return false; } catch (e) {
                if (!(e instanceof TypeError)) return false;
            }
            const custom = [1, 2];
            custom[Symbol.iterator] = function* () { yield 4; yield 2; };
            const [a, b] = custom;
            const keys = [];
            const items = [0, 1, 2, 3];
            for (const k in items) {
                if (typeof k !== 'string') return false;
                keys.push(k);
                if (k === '0') delete items[1];
                if (k === '2') items.length = 1;
            }
            if (keys.join() !== '0,2') return false;
            Object.defineProperty(String.prototype, 'receiver', {
                configurable: true,
                get() { return () => this; }
            });
            if ('text'.receiver() !== 'text') return false;
            delete String.prototype.receiver;
            return a === 4 && b === 2 && 'x'.concat('y', '', '中文', '😀') === 'xy中文😀';
        })()
    )JS"),
        "property order, array length or iterator semantics changed");

    js.Run(R"JS(
        globalThis.checkNumbers = function () {
            var counter = 2147483647;
            var extra = 2;
            function accumulate() {
                var sum = 0;
                sum += counter;
                sum += extra;
                sum += counter;
                return sum;
            }
            if (accumulate() !== 4294967296) return false;
            extra = 'x';
            if (accumulate() !== '2147483647x2147483647') return false;
            function increment() { counter++; }
            function decrement() { counter--; }
            increment();
            if (counter !== 2147483648) return false;
            counter = -2147483648;
            decrement();
            if (counter !== -2147483649) return false;
            counter = 41n;
            increment();
            if (counter !== 42n) return false;
            const saved = [];
            for (let i = 0; i < 5000; i++) {
                const n = (BigInt(i) - 2500n) << BigInt(i % 260);
                if ((n + 1n) * (n - 1n) !== n * n - 1n) return false;
                const text = (i + 0.25).toFixed(2);
                if (text !== String(i) + '.25') return false;
                if (i % 100 === 0) saved.push(text);
            }
            const number = 1.25;
            return saved.every((v, i) => v === String(i * 100) + '.25') &&
                number.toPrecision(3) === '1.25' && number.toExponential(2) === '1.25e+0' &&
                number.toFixed(100) === '1.25' + '0'.repeat(98) &&
                (-0).toFixed(2) === '0.00' && (-0.001).toFixed(2) === '-0.00' &&
                Number.MIN_VALUE.toExponential(100).endsWith('e-324') &&
                (1e21).toFixed(100) === '1e+21';
        };
    )JS");
    Check(js.Call<bool>("checkNumbers"), "numeric operations changed on first use");
    js.CollectGarbage();
    Check(js.Call<bool>("checkNumbers"), "numeric operations changed after collection");
}

/**
 * @brief Exercise dense sorting, property assignment, numeric coercion and weak key ownership.
 */
void CheckBuiltinSemantics() {
    /**
     * @brief Run the same checks on each backend and collect between weak map operations.
     */
    Interpreter js;
    Check(
        js.Evaluate<bool>(R"JS(
            (() => {
                'use strict';
                const strings = ['猫', 'a', '', '😀', '10', '2', 'a', '\0', '\uffff'];
                if (strings.sort() !== strings ||
                    strings.join('|') !== '|\0|10|2|a|a|猫|😀|\uffff') return false;
                const sparse = ['z', , undefined, 'a'];
                sparse.sort();
                if (sparse.join() !== 'a,z,,' || !(2 in sparse) || 3 in sparse) return false;
                const reversed = ['a', 'b'].sort((a, b) => b < a ? -1 : 1);
                if (reversed.join() !== 'b,a') return false;
                const objects = [{id: 1}, {id: 2}, {id: 3}];
                if (objects.sort().map(v => v.id).join() !== '1,2,3') return false;
                try { Object.freeze(['z', 'a']).sort(); return false; } catch (e) {
                    if (!(e instanceof TypeError)) return false;
                }
                function store(object, value) { object.field = value; }
                const target = {field: 0};
                const saved = {id: 42};
                store(target, saved);
                if (target.field !== saved) return false;
                store(target, 3);
                let received = 0;
                Object.defineProperty(target, 'field', {set(v) { received = v; }});
                store(target, 42);
                if (received !== 42) return false;
                Object.defineProperty(Number.prototype, 'receiver', {
                    configurable: true, get() { return () => this; }
                });
                if ((1.25).receiver() !== 1.25) return false;
                delete Number.prototype.receiver;
                function add(x, y) { x += y; return x; }
                return add(0.25, 1.75) === 2 && Number.isNaN(add(Infinity, -Infinity)) &&
                    Object.is(add(-0, -0), -0) && add(1.25, 'a') === '1.25a';
            })()
        )JS"),
        "sorting, assignment or numeric method semantics changed");

    js.Run(R"JS(
        globalThis.key = {};
        globalThis.table = new WeakMap([[key, {id: 42}]]);
        globalThis.members = new WeakSet([key]);
        globalThis.removed = new WeakMap([[key, key]]);
        if (!removed.delete(key) || removed.delete(key)) throw Error('delete');
        for (let i = 0; i < 20000; ++i) {
            const temp = {};
            table.set(temp, {i, temp});
            members.add(temp);
            if (i % 2) members.delete(temp);
        }
        removed.set(key, key);
        removed = null;
    )JS");
    js.CollectGarbage();
    Check(
        js.Evaluate<bool>("members.has(key) && table.get(key).id === 42"),
        "collecting one weak table damaged another one");
    js.Run("key = null");
    js.CollectGarbage();
    js.Run("members = table = null");
    js.CollectGarbage();
}

/**
 * @brief Exercise old roots, new cycles and weak keys across automatic and manual collections.
 */
void CheckCrossGenerationReferences() {
    /**
     * @brief One shared heap where collections in the root must preserve sibling references.
     */
    Interpreter root;
    auto        js = root.CreateContext();
    js.Run(R"JS(
        globalThis.owner = {child: null};
        globalThis.lookup = new WeakMap();
        globalThis.previous = {id: 42};
    )JS");
    root.CollectGarbage();
    js.Run(R"JS(
        owner.child = {parent: owner, previous};
        previous = null;
        lookup.set(owner.child, {token: 41});
        for (let i = 0; i < 120000; ++i) {
            const item = {i};
            item.cycle = item;
            if (i % 4000 === 0) {
                owner['p' + i] = item;
                owner.latest = item;
                item.owner = owner;
            }
        }
    )JS");
    root.CollectGarbage();
    Check(
        js.Evaluate<bool>(R"JS(
        owner.child.parent === owner && owner.child.previous.id === 42 &&
        lookup.get(owner.child).token === 41 && owner.latest.i === 116000 &&
        owner.p0.cycle.owner === owner
    )JS"),
        "a reachable cross-generation edge was lost");
    js.Run("owner = lookup = null");
    root.CollectGarbage();
    Check(root.Evaluate<int>("6 * 7") == 42, "sibling collection damaged the root context");
}

}  // namespace

/**
 * @brief Exercise the file and object workflow end to end in an ordinary interpreter.
 */
void CheckHostWorkflow() {
    CheckRepeatedExecution();
    CheckBytecode();
    CheckEngineSemantics();
    CheckBuiltinSemantics();
    CheckCrossGenerationReferences();
    Interpreter js;
    CheckFiles(js);
    CheckObjects(js);
    js.Run("const cycle = {}; cycle.self = cycle; cycle;");
}

}  // namespace XOS::Interpreter::Test
