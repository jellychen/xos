/**
 * @file interpreter-tests.cc
 * @brief Exercises native bindings and independent V8 interpreters in a single process.
 */

#include <components/interpreter/interpreter.h>

#include <cstdint>
#include <cstdio>
#include <array>
#include <future>
#include <latch>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>

namespace XOS::Interpreter::Test {

/**
 * @brief Run JSON and native record interoperability checks.
 */
void CheckJsonConversions();

/**
 * @brief Check script loading, writable objects and constructors through the host API.
 */
void CheckHostWorkflow();

}  // namespace XOS::Interpreter::Test

/**
 * @brief Demonstrates a host type with a custom text representation in JavaScript.
 */
enum class Theme {
    /** @brief Dark appearance. */
    DARK,
    /** @brief Light appearance. */
    LIGHT,
};

namespace XOS::Interpreter {

/**
 * @brief Converts the application's theme between a native enum and named script values.
 */
template <>
struct ValueConverter<Theme> {
    /**
     * @brief Write the JavaScript name of a native theme.
     * @param theme Native appearance selection.
     * @return Owned theme name.
     */
    static Value ToValue(Theme theme) {
        return theme == Theme::DARK ? "dark" : "light";
    }

    /**
     * @brief Read the JavaScript name of a native theme.
     * @param value String value supplied by the caller.
     * @return Corresponding native theme.
     */
    static Theme FromValue(const Value& value) {
        if (value.GetString() == "dark") {
            return Theme::DARK;
        }
        if (value.GetString() == "light") {
            return Theme::LIGHT;
        }
        throw std::invalid_argument("unknown theme");
    }
};

}  // namespace XOS::Interpreter

namespace {

using XOS::Interpreter::Class;
using XOS::Interpreter::Interpreter;
using XOS::Interpreter::Object;
using XOS::Interpreter::Value;

/**
 * @brief Simple stateful native class with observable ownership.
 */
class Counter final {
public:

    /**
     * @brief Create an independent counter.
     * @param start Initial count.
     */
    explicit Counter(int start = 0) : count_(start) {
        ++live_;
    }

    /**
     * @brief Ensure class results can be constructed directly in their final storage.
     * @param other Instance that cannot be copied.
     */
    Counter(const Counter& other) = delete;

    /**
     * @brief Prevent assignment from bypassing the instance's ownership checks.
     * @param other Instance that cannot be copied.
     * @return Unavailable assignment result.
     */
    Counter& operator=(const Counter& other) = delete;

    /**
     * @brief Record that an interpreter or owner released this instance.
     */
    ~Counter() {
        --live_;
    }

    /**
     * @brief Update the instance's count.
     * @param amount Amount to add.
     * @return Updated count.
     */
    int Add(int amount) {
        count_ += amount;
        return count_;
    }

    /**
     * @brief Read the current count.
     * @return Current count.
     */
    int Get() const noexcept {
        return count_;
    }

    /**
     * @brief Create an independent counter at the current value.
     * @return Newly owned native instance.
     */
    std::unique_ptr<Counter> Copy() const {
        return std::make_unique<Counter>(count_);
    }

    /**
     * @brief Count live objects in the binding test thread.
     * @return Number of tracked objects.
     */
    static int GetLive() {
        return live_;
    }

private:

    /** @brief Count held independently by each object. */
    int count_;

    /** @brief Native instances owned by the single-threaded binding test. */
    static inline int live_ = 0;
};

/**
 * @brief Fail a test with its specific assertion message.
 * @param condition Test assertion.
 * @param message Message displayed on failure.
 */
void Check(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error(std::string(message));
    }
}

/**
 * @brief Verify a script produces a boolean true.
 * @param interpreter Runtime used for the script.
 * @param script JavaScript assertion expression.
 */
void CheckScript(Interpreter& interpreter, std::string_view script) {
    /** @brief Owned result used to check the exact boolean type. */
    const auto result = interpreter.Evaluate(script);
    if (result.GetType() != XOS::Val::Type::BOOL || !*result.As<bool>()) {
        throw std::runtime_error("JavaScript assertion failed: " + std::string(script));
    }
}

/**
 * @brief Adds two integers through the free function binding.
 * @param left First addend.
 * @param right Second addend.
 * @return Sum of the two arguments.
 */
int AddNumbers(int left, int right) {
    return left + right;
}

/**
 * @brief Verify startup can occur concurrently and globals remain independent.
 */
void CheckParallelStartup() {
    /** @brief Starts both isolates from separate threads on their first use of the process runtime.
     */
    std::latch start(2);
    const auto run = [&start](int seed) {
        start.arrive_and_wait();
        Interpreter interpreter;
        interpreter.ExposeConstant("seed", seed);
        static_cast<void>(interpreter.Evaluate("let state = seed;"));
        for (int iteration = 0; iteration < 10; ++iteration) {
            static_cast<void>(interpreter.Evaluate("++state"));
        }
        return interpreter.Evaluate("state").As<int>();
    };

    /** @brief Overlapping interpreter lifetimes on independent threads. */
    auto first  = std::async(std::launch::async, run, 100);
    auto second = std::async(std::launch::async, run, 200);
    Check(first.get() == 110 && second.get() == 210, "parallel isolates shared state");
}

/**
 * @brief Verify same-thread isolates survive creation and destruction in any order.
 */
void CheckInstanceLifetime() {
    /** @brief First isolate is destroyed while the second remains in use. */
    auto        first = std::make_unique<Interpreter>();
    Interpreter second;
    first->ExposeConstant("id", 42);
    first->ExposeFunction("increment", [](int value) { return value + 1; });
    static_cast<void>(first->Evaluate("Array.prototype.marker = 99; let state = 2;"));
    CheckScript(*first, "increment(id) === 43 && state === 2");
    CheckScript(
        second,
        "typeof id === 'undefined' && typeof state === 'undefined' && "
        "typeof increment === 'undefined' && Array.prototype.marker === undefined");
    static_cast<void>(second.Evaluate("let state = 9;"));
    first.reset();
    CheckScript(second, "++state === 10");

    /** @brief A newly started runtime receives a fresh context. */
    Interpreter third;
    CheckScript(third, "typeof state === 'undefined'");
}

/**
 * @brief Verify typed binding behavior, native lifetimes and error propagation.
 */
void CheckBindings() {
    /** @brief Observe the lifetime of a native object published directly by the host. */
    std::weak_ptr<Counter> existing;
    {
        Interpreter interpreter;

        /** @brief Shared descriptor for native objects and JavaScript constructors. */
        Class<Counter> counter;
        counter.Constructor<int>().Method("add", &Counter::Add).Method("get", &Counter::Get);

        /** @brief Existing native object also accessible from JavaScript. */
        auto object = std::make_shared<Counter>(10);
        existing    = object;
        interpreter.ExposeConstant("LIMIT", 9);
        interpreter.ExposeConstant("BIG", std::numeric_limits<std::uint64_t>::max());
        interpreter.ExposeObject(
            "settings",
            {
                {    "title",          "\xe7\x82\xb9"},
                {     "list", Value::Array({1, true})},
                {"__proto__",                      17}
        });
        interpreter.ExposeObject("counter", object, counter);
        interpreter.ExposeClass("Counter", counter);
        interpreter.ExposeClass("Other", counter);
        interpreter.ExposeFunction("add", AddNumbers);
        interpreter.ExposeFunction("echo", [](std::string_view input) { return input; });
        interpreter.ExposeFunction("read", [](const Value& data) { return data; });
        interpreter.ExposeFunction("noop", [] {});
        interpreter.ExposeFunction(
            "fail", []() -> void { throw std::logic_error("host failure"); });

        CheckScript(interpreter, "LIMIT = 5; LIMIT === 9 && delete globalThis.LIMIT === false");
        CheckScript(
            interpreter, "BIG === 18446744073709551615n && add(2, 3) === 5 && noop() === null");
        CheckScript(
            interpreter,
            "add(-2147483648, 0) === -2147483648 && add(2147483647n, -0) === 2147483647");
        CheckScript(interpreter, R"JS(
            [1.5, 2147483648, NaN, Infinity].every(value => {
                try { add(value, 0); } catch { return true; }
                return false;
            })
        )JS");
        CheckScript(
            interpreter,
            "settings.title === '\\u70b9' && settings.list[1] && "
            "settings.__proto__ === 17 && Object.getPrototypeOf(settings) === Object.prototype");
        CheckScript(interpreter, R"(echo("a\0\u70b9") === "a\0\u70b9")");
        CheckScript(
            interpreter,
            "const a = new Counter(2), b = new Counter(4); "
            "a instanceof Counter && a.add(5) === 7 && a.get() === 7 && b.get() === 4");
        CheckScript(interpreter, "class Derived extends Counter {}; new Derived(3).get() === 3");
        CheckScript(
            interpreter,
            "(() => { try { Counter.prototype.add.call(new Other(1), 1); } "
            "catch (e) { return true; } return false; })()");
        CheckScript(
            interpreter,
            "(() => { try { Counter(1); } catch (e) { return true; } return false; })()");
        CheckScript(interpreter, "counter.add(3) === 13");
        Check(object->Get() == 13, "published native object did not retain identity");
        object.reset();
        Check(!existing.expired(), "published object was released too early");

        CheckScript(
            interpreter,
            "(() => { try { add('2', 3); } catch (e) { "
            "return e.message.includes('incompatible'); } return false; })()");
        CheckScript(
            interpreter,
            "(() => { try { add(1); } catch (e) { "
            "return e.message.includes('wrong number'); } return false; })()");
        CheckScript(
            interpreter,
            "(() => { try { fail(); } catch (e) { "
            "return e.message === 'host failure'; } return false; })()");
        CheckScript(
            interpreter,
            "(() => { try { read({ get x() { throw new Error('getter'); } }); } "
            "catch (e) { return e.message === 'getter'; } return false; })()");
        CheckScript(
            interpreter,
            "(() => { const v = {}; v.self = v; try { read(v); } "
            "catch (e) { return e.message.includes('cyclic'); } return false; })()");
        CheckScript(
            interpreter,
            "(() => { try { read(new Array(0xffffffff)); } "
            "catch (e) { return e.message.includes('transfer size'); } return false; })()");
        CheckScript(interpreter, "({get n() { return read({x: [2, 3]}); }}).n.x[1] === 3");

        /** @brief Native script result and key lookup after V8 handles leave their scope. */
        const auto  result = interpreter.Evaluate("({sum: a.get() + b.get(), ids: [, BIG]})");
        const auto* ids    = result.Find("ids");
        Check(
            result.Find("sum") && result.Find("sum")->As<int>() == 11 && ids && ids->At(0) &&
                ids->At(0)->GetType() == XOS::Val::Type::NULL_VALUE && ids->At(1) &&
                ids->At(1)->As<std::uint64_t>() == std::numeric_limits<std::uint64_t>::max(),
            "unexpected evaluated object");

        /** @brief Error includes the user-provided origin and actual line. */
        bool reported = false;
        try {
            static_cast<void>(
                interpreter.Evaluate("\nthrow new Error('script failure');", "sample.js"));
        } catch (const std::runtime_error& error) {
            reported =
                std::string_view(error.what())
                    .find("sample.js:2: Uncaught Error: script failure") != std::string_view::npos;
        }
        Check(reported, "script failure did not include the origin and line");

        /** @brief Duplicate globals must fail without replacing the original binding. */
        bool rejected = false;
        try {
            interpreter.ExposeConstant("LIMIT", 100);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        Check(rejected, "duplicate binding accepted");
        CheckScript(interpreter, "LIMIT === 9 && counter.get() === 13");
    }
    Check(
        existing.expired() && Counter::GetLive() == 0, "native instances outlived the interpreter");
}

/**
 * @brief Verify short binding registration and modifications to existing JavaScript objects.
 */
void CheckSimpleBindings() {
    /** @brief Runtime with a mixed object, two constructors and an existing native instance. */
    Interpreter interpreter;
    auto        counter = std::make_shared<Counter>(10);
    interpreter.Bind("VERSION", "v1")
        .Bind("add", AddNumbers)
        .Bind(
            "host",
            {
                {"limit", 8},
                {"mul", [](int left, int right) { return left * right; }}
    })
        .BindClass<Counter>("Counter", {{"get", &Counter::Get}, {"add", &Counter::Add}})
        .BindClass<Counter, int>("Started", {{"get", &Counter::Get}})
        .BindClass<Counter>(
            "FactoryCounter",
            [offset = 5](int start) -> std::unique_ptr<Counter> {
                if (start < 0) {
                    return {};
                }
                return std::make_unique<Counter>(start + offset);
            },
            {{"get", &Counter::Get}})
        .Bind("shared", counter, {{"add", &Counter::Add}});
    CheckScript(interpreter, "VERSION === 'v1' && add(host.mul(2, 3), host.limit) === 14");
    CheckScript(interpreter, "new Counter().add(2) === 2 && new Started(9).get() === 9");
    CheckScript(interpreter, "new FactoryCounter(3).get() === 8");
    Check(
        interpreter.New("Started", 9).CallMethod<int>("get") == 9 &&
            interpreter.New("FactoryCounter", 3).CallMethod<int>("get") == 8,
        "C++ construction did not invoke the native constructor or factory");
    CheckScript(
        interpreter,
        "(() => { try { new FactoryCounter(-1); } catch (e) { "
        "return e.message.includes('did not return'); } return false; })()");
    CheckScript(interpreter, "shared.add(7) === 17");
    Check(counter->Get() == 17, "short native object binding lost identity");

    /** @brief Handles retained for a global object and a script-created nested object. */
    auto host   = interpreter.GetObject("host");
    auto nested = interpreter.EvaluateObject("const privateObject = {nested: {}}; privateObject")
                      .GetObject("nested");
    host.Bind("extra", 4).Bind("negate", [](int value) { return -value; });
    host.Bind(
        "tools",
        {
            {"run", [] { return true; }}
    });
    nested.Bind("score", 12).Bind("next", [](int value) { return value + 1; });
    interpreter.GetObject("Counter").Bind("label", [] { return "counter"; });
    CheckScript(interpreter, "host.negate(host.extra) === -4 && host.tools.run()");
    CheckScript(interpreter, "Counter.label() === 'counter'");
    CheckScript(interpreter, "privateObject.nested.next(privateObject.nested.score) === 13");
    Check(nested.Get<int>("score") == 12, "typed property read failed");

    // A handle keeps its original object even if JavaScript stores another value at its path.
    CheckScript(
        interpreter, "privateObject.nested = {score: 99}; privateObject.nested.score === 99");
    Check(nested.Get<int>("score") == 12, "property replacement changed object identity");

    /** @brief Invalid registrations must leave the target property absent. */
    bool rejected = false;
    try {
        host.Bind(
            "badGroup",
            {
                {"duplicate", [] {}},
                {"duplicate",     1}
        });
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Check(rejected, "duplicate field accepted");
    CheckScript(interpreter, "typeof host.badGroup === 'undefined' && host.negate(7) === -7");

    /** @brief Object handle retained after its interpreter is destroyed by the host. */
    auto owner   = std::make_unique<Interpreter>();
    auto expired = owner->EvaluateObject("({saved: true})");
    owner->Bind("closure", [expired] { return expired.Get<bool>("saved"); });
    CheckScript(*owner, "closure()");
    owner.reset();
    rejected = false;
    try {
        static_cast<void>(expired.Get("saved"));
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Check(rejected, "object handle retained a dead interpreter");
}

/**
 * @brief Verify typed C++ data, custom converters and dynamic callback arguments.
 */
void CheckTypedData() {
    /** @brief Nested data using a string map, vector and optional integer. */
    using Config = std::unordered_map<std::string, std::vector<std::optional<int>>>;
    const Config config{
        {"values", {1, std::nullopt, 4}}
    };
    Interpreter interpreter;
    interpreter.Bind("config", config)
        .Bind("fixed", std::array{2, 8})
        .Bind("roundTrip", [](const Config& input) { return input; })
        .Bind("theme", Theme::LIGHT)
        .Bind(
            "otherTheme",
            [](Theme input) { return input == Theme::LIGHT ? Theme::DARK : Theme::LIGHT; })
        .Bind("count", [](std::span<const Value> arguments) { return arguments.size(); })
        .Bind(
            "last",
            [](std::span<const Value> arguments) -> const Value& { return arguments.back(); })
        .Bind("pairSum", [](std::array<int, 2> input) { return input[0] + input[1]; });

    CheckScript(interpreter, "config.values[1] === null && roundTrip(config).values[2] === 4");
    CheckScript(interpreter, "pairSum(fixed) === 10 && otherTheme(theme) === 'dark'");
    CheckScript(interpreter, "count() === 0 && count(1,2,3,4,5,6,7,8,9,10) === 10");
    CheckScript(
        interpreter, "last('small') === 'small' && last(1,2,3,4,5,6,7,8,9,'large') === 'large'");
    Check(
        interpreter.EvaluateAs<Config>("roundTrip(config)") == config,
        "typed nested C++ values did not round-trip");
    Check(
        interpreter.EvaluateAs<Theme>("otherTheme('light')") == Theme::DARK,
        "custom data converter was not used");
    Check(
        interpreter.EvaluateAs<std::vector<int>>("new Uint16Array([256, 512])") ==
            std::vector<int>{256, 512},
        "typed array did not convert");
    /** @brief Binary data uses a view into a buffer with bytes outside the UTF-8 range. */
    const std::array<std::uint8_t, 4> bytes{0, 0xff, 0x80, 7};
    interpreter.Bind("bytes", std::span(bytes));
    interpreter.Bind("echoBytes", [](std::span<const std::uint8_t> data) { return data; });
    CheckScript(
        interpreter,
        "bytes instanceof ArrayBuffer && new Uint8Array(echoBytes(new DataView(bytes, 1, 2)))"
        ".join(',') === '255,128'");
    Check(
        interpreter.EvaluateAs<std::vector<std::uint8_t>>("new Uint8Array(bytes, 1, 2)") ==
            std::vector<std::uint8_t>{0xff, 0x80},
        "binary view bytes did not round-trip");
    Check(
        interpreter.EvaluateAs<std::vector<int>>("new Set([4, 7])") == std::vector<int>{4, 7},
        "Set did not convert in insertion order");
    Check(
        interpreter.EvaluateAs<std::map<std::string, int>>("new Map([['n', 42]])").at("n") == 42,
        "string-keyed Map did not convert");
    CheckScript(
        interpreter,
        "(() => { try { pairSum([1]); } catch (e) { "
        "return e.message.includes('length'); } return false; })()");

    interpreter.Bind("makeArrays", [large = Value::TakeArray(std::vector<Value>(257, 7))] {
        return Value::Array({Value::Array({}), Value::Array({1, "two", 3}), large});
    });
    CheckScript(interpreter, R"JS(
        (() => {
            Object.defineProperty(Array.prototype, '0', {
                set() { throw new Error('inherited setter'); }, configurable: true,
            });
            try {
                const [empty, small, large] = makeArrays();
                return Array.isArray(empty) && empty.length === 0 && small[1] === 'two' &&
                    Object.hasOwn(small, 0) && small[0] === 1 &&
                    Object.hasOwn(large, 0) && large.length === 257 && large[256] === 7;
            } finally {
                delete Array.prototype[0];
            }
        })()
    )JS");
}

/**
 * @brief Exercise typed global calls and alias a large JavaScript object without snapshotting it.
 */
void CheckGlobalOperations() {
    Interpreter interpreter;
    interpreter.Evaluate<void>(R"JS(
        globalThis.limit = 40;
        globalThis.same = function (value) { return this.model === value; };
        globalThis.read = function (key) { return this.model[key]; };
        globalThis.makeFunction = () => () => 42;
        makeFunction();
    )JS");
    auto model = interpreter.Evaluate<Object>(R"JS(
        (() => {
            const value = {items: Array(50_000).fill(7), handle: () => 42};
            value.self = value;
            return value;
        })()
    )JS");
    interpreter.Bind("model", model)
        .Bind(
            "group",
            {
                {"original", model}
    });
    interpreter.Get<Object>("group").Bind("alias", model);
    interpreter.Evaluate<void>("group.alias.items[0] = 21; group.alias.self");
    CheckScript(
        interpreter,
        "model === group.original && model === group.alias && model.self === model && "
        "model.items.length === 50000 && model.items[0] === 21 && model.handle() === 42");
    Check(interpreter.Get<int>("limit") == 40, "typed global get returned the wrong value");
    Check(
        interpreter.Call<bool>("same", model),
        "global call lost its receiver or argument identity");
    Check(
        interpreter.Call<Object>("read", "handle").Call<int>() == 42,
        "global call did not retain a callable result");
    interpreter.Call<void>("makeFunction");

    /**
     * @brief Foreign objects cannot be installed and failures leave the global name available.
     */
    Interpreter other;
    const auto  foreign  = other.Evaluate<Object>("({})");
    bool        rejected = false;
    try {
        interpreter.Bind(
            "invalid",
            {
                {"foreign", foreign}
        });
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Check(rejected, "group accepted an object from another interpreter");
    CheckScript(interpreter, "typeof invalid === 'undefined'");
}

/**
 * @brief Verify ownership transfer and borrowed callback results for large payloads.
 */
void CheckLargeTransfers() {
    Interpreter interpreter;

    /**
     * @brief Source bytes stay independently mutable after binding them to an ArrayBuffer.
     */
    std::vector<std::byte> bytes(1'048'576, std::byte{0x5a});
    interpreter.Bind("payload", bytes);
    interpreter.Bind(
        "host",
        {
            {"size", bytes.size()}
    });
    interpreter.Get<Object>("host").Bind("slice", std::span(bytes).subspan(10, 16));
    bytes.front() = std::byte{0x20};
    CheckScript(interpreter, R"JS(
        payload.byteLength === host.size && new Uint8Array(payload)[0] === 0x5a &&
            host.slice.byteLength === 16 && new Uint8Array(host.slice)[0] === 0x5a
    )JS");

    /**
     * @brief A moved large array reuses the caller's element storage during conversion.
     */
    std::vector<Value> items(512, Value("a long value shared by each element"));
    const auto*        storage = items.data();
    const auto         adopted = XOS::Interpreter::ToValue(std::move(items));
    Check(adopted.GetArray().data() == storage, "large transfer array copied its element storage");

    /**
     * @brief Bind supports moved data both directly and inside a group of properties.
     */
    std::vector<Value> pending(512, 7);
    interpreter.Bind("largeArray", std::move(pending));
    interpreter.Bind(
        "arrays",
        {
            {"grouped", std::vector<Value>(512, 8)}
    });
    interpreter.Get<Object>("arrays").Bind("property", std::vector<Value>(512, 9));
    Check(pending.empty(), "binding did not consume the moved array");
    CheckScript(
        interpreter,
        "largeArray[511] === 7 && arrays.grouped[511] === 8 && arrays.property[511] === 9");

    interpreter.Bind("echoArray", [](const std::vector<int>& values) -> const std::vector<int>& {
        return values;
    });
    interpreter.Bind(
        "tail", [](const std::string& value) { return std::string_view(value).substr(1); });
    CheckScript(interpreter, R"JS(
        echoArray(Array(512).fill(42))[511] === 42 &&
            tail('x' + 'y'.repeat(4096)) === 'y'.repeat(4096)
    )JS");
}

/**
 * @brief Verify C++ can retain, pass, inspect and invoke JavaScript object identities.
 */
void CheckObjectCalls() {
    /** @brief Function received from JavaScript and retained after the binding returns. */
    std::optional<Object> callback;
    Interpreter           interpreter;
    interpreter.Bind("remember", [&](Object function) {
        callback = function;
        return function;
    });
    CheckScript(interpreter, "(() => { const f = x => x + 40; return remember(f) === f; })()");
    Check(callback && callback->IsCallable(), "JavaScript callback was not retained");
    Check(callback->Call<int>(2) == 42, "retained callback returned an unexpected value");

    /** @brief Object with data, methods, and a method returning a new object. */
    auto object = interpreter.EvaluateObject(
        "({base: 30, add(x) { return this.base + x; }, clone() { return { base: this.base }; }})");
    Check(!object.IsCallable(), "plain object reported itself as callable");
    Check(object.CallMethod<int>("add", 12) == 42, "JavaScript method lost its receiver");
    Check(
        object.CallMethod<Object>("clone").GetValue<std::map<std::string, int>>().at("base") == 30,
        "returned object was not readable");

    /** @brief Function receiving JavaScript objects directly without copying identity. */
    auto same = interpreter.EvaluateObject("(a, b) => a === b");
    Check(same.Call<bool>(object, object), "C++ arguments lost JavaScript object identity");
    Check(
        !same.Call<bool>(object, object.CallMethod<Object>("clone")),
        "different objects compared equal");
    interpreter.EvaluateObject("() => () => {}").Call<void>();
    Check(
        interpreter.EvaluateObject("() => x => x + 2").Call<Object>().Call<int>(40) == 42,
        "returned JavaScript function was not callable");

    /** @brief Test a failed cross-isolate call without opening a foreign V8 handle. */
    Interpreter other;
    auto        foreign  = other.EvaluateObject("({})");
    bool        rejected = false;
    try {
        static_cast<void>(same.Call<bool>(object, foreign));
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Check(rejected, "call accepted an object from another interpreter");
}

/**
 * @brief Verify explicit collection, native lifetime and per-isolate memory reporting.
 */
void CheckGarbageCollection() {
    /** @brief Independent runtimes measured before constructing any native instances. */
    Interpreter interpreter;
    Interpreter other;
    const auto  baseline = interpreter.GetMemoryStats();
    Check(
        baseline.heap_limit_bytes_ >= baseline.total_heap_bytes_ &&
            baseline.total_heap_bytes_ >= baseline.used_heap_bytes_ &&
            baseline.native_contexts_ != 0,
        "V8 returned inconsistent heap statistics");

    interpreter.BindClass<Counter>(
        "Counter",
        {
            {"get", &Counter::Get}
    });
    std::weak_ptr<int> capture;
    {
        /** @brief Object retained by C++ with a callback that owns native state. */
        auto object = interpreter.EvaluateObject("new Counter()");
        auto native = std::make_shared<int>(42);
        capture     = native;
        object.Bind("value", [native] { return *native; });
        native.reset();

        interpreter.CollectGarbage();
        const auto retained = interpreter.GetMemoryStats();
        Check(
            retained.native_instances_ == 1 && retained.retained_object_handles_ == 1 &&
                object.CallMethod<int>("value") == 42 && !capture.expired(),
            "GC released an object or callback still retained by C++");
        Check(other.GetMemoryStats().native_instances_ == 0, "memory statistics mixed isolates");
    }

    interpreter.CollectGarbage();
    const auto collected = interpreter.GetMemoryStats();
    Check(
        collected.native_instances_ == 0 && collected.retained_object_handles_ == 0 &&
            Counter::GetLive() == 0 && capture.expired(),
        "explicit GC did not release an unreachable native object and callback");

    /** @brief Binary ArrayBuffer allocation accounted outside the V8 object heap. */
    auto buffer = interpreter.EvaluateObject("new ArrayBuffer(1024 * 1024)");
    Check(
        interpreter.GetMemoryStats().external_bytes_ >= 1024 * 1024 &&
            buffer.Get<int>("byteLength") == 1024 * 1024,
        "ArrayBuffer allocation was absent from V8 statistics");
}

/**
 * @brief Verify native results use their registered methods and follow wrapper lifetime.
 */
void CheckReturnedInstances() {
    int                    constructorCalls = 0;
    std::weak_ptr<Counter> lastShared;
    Interpreter            interpreter;
    interpreter
        .BindClass<Counter>(
            "Counter",
            [&](int start) {
                ++constructorCalls;
                return std::make_unique<Counter>(start);
    },
            {{"add", &Counter::Add}, {"get", &Counter::Get}, {"copy", &Counter::Copy}})
        .BindClass<Counter>("OtherCounter", {{"get", &Counter::Get}})
        .Bind("byValue", [](int start) { return Counter(start); })
        .Bind("unique", [](int start) { return std::make_unique<Counter>(start); })
        .Bind(
            "shared",
            [&](int start) {
                auto counter = std::make_shared<Counter>(start);
                lastShared   = counter;
                return counter;
            })
        .Bind("empty", [] { return std::shared_ptr<Counter>{}; });

    CheckScript(interpreter, R"JS(
        (() => {
            const a = byValue(2);
            const b = unique(4);
            const c = a.copy();
            return a instanceof Counter && b instanceof Counter && c instanceof Counter &&
                !(a instanceof OtherCounter) && a.add(3) === 5 && b.get() === 4 &&
                c.get() === 2 && empty() === null;
        })()
    )JS");
    Check(constructorCalls == 0, "returning existing native instances ran the class constructor");

    {
        const auto counter = interpreter.Call<Object>("shared", 40);
        interpreter.CollectGarbage();
        Check(!lastShared.expired(), "a retained result lost its native instance");
        Check(
            counter.CallMethod<int>("add", 2) == 42 && lastShared.lock()->Get() == 42,
            "JavaScript did not use the original shared instance");
    }
    interpreter.CollectGarbage();
    Check(lastShared.expired() && Counter::GetLive() == 0, "returned native instances survived GC");

    Interpreter other;
    other.Bind("makeCounter", [] { return std::make_unique<Counter>(); });
    CheckScript(other, R"JS(
        (() => {
            try { makeCounter(); } catch (e) { return e.message.includes('not registered'); }
            return false;
        })()
    )JS");
    Check(Counter::GetLive() == 0, "a failed native result conversion leaked the instance");
}

}  // namespace

/**
 * @brief Run isolated startup, binding and lifetime checks.
 * @return Zero on success and one on failure.
 */
int main() {
    try {
        CheckParallelStartup();
        CheckInstanceLifetime();
        CheckBindings();
        CheckSimpleBindings();
        CheckTypedData();
        XOS::Interpreter::Test::CheckJsonConversions();
        XOS::Interpreter::Test::CheckHostWorkflow();
        CheckGlobalOperations();
        CheckLargeTransfers();
        CheckObjectCalls();
        CheckGarbageCollection();
        CheckReturnedInstances();
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
