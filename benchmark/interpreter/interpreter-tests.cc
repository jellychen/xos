/**
 * @file interpreter-tests.cc
 * @brief Exercises native bindings and independent JavaScript interpreters in a single process.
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
#include <vector>

namespace XOS::Interpreter::Test {

/**
 * @brief Run JSON and native record interoperability checks.
 */
void CheckJsonConversions();

/**
 * @brief Check script loading, writable objects and constructors through the host API.
 */
void CheckHostWorkflow();

/**
 * @brief Check live class fields, typed callbacks and shared ArrayBuffer ownership.
 */
void CheckHostApi();

}  // namespace XOS::Interpreter::Test

/**
 * @brief Demonstrates a host type with a custom text representation in JavaScript.
 */
enum class Theme {
    /**
     * @brief Dark appearance.
     */
    DARK,
    /**
     * @brief Light appearance.
     */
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
using XOS::Interpreter::ScriptException;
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

    /**
     * @brief Count held independently by each object.
     */
    int count_;

    /**
     * @brief Native instances owned by the single-threaded binding test.
     */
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
    /**
     * @brief Owned result used to check the exact boolean type.
     */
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
    /**
     * @brief Starts both isolates from separate threads on their first use of the process runtime.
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

    /**
     * @brief Overlapping interpreter lifetimes on independent threads.
     */
    auto first  = std::async(std::launch::async, run, 100);
    auto second = std::async(std::launch::async, run, 200);
    Check(first.get() == 110 && second.get() == 210, "parallel isolates shared state");
}

/**
 * @brief Verify same-thread isolates survive creation and destruction in any order.
 */
void CheckInstanceLifetime() {
    /**
     * @brief First isolate is destroyed while the second remains in use.
     */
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

    /**
     * @brief A newly started runtime receives a fresh context.
     */
    Interpreter third;
    CheckScript(third, "typeof state === 'undefined'");
}

/**
 * @brief Share an isolate while keeping each context's state, handles and bindings independent.
 */
void CheckSharedContexts() {
    auto       root       = std::make_unique<Interpreter>();
    auto       first      = root->CreateContext();
    auto       second     = first.CreateContext();
    const auto rootObject = root->EvaluateObject("({ value: 1 })");
    root->Run("globalThis.marker = 1; Object.prototype.fromRoot = true;");
    first.Bind("marker", 2);
    second.Bind("marker", 3);
    CheckScript(*root, "marker === 1 && ({}).fromRoot === true");
    CheckScript(first, "marker === 2 && ({}).fromRoot === undefined");
    CheckScript(second, "marker === 3 && ({}).fromRoot === undefined");

    const auto heap = root->GetMemoryStats();
    Check(
        heap.native_contexts_ == 3 && first.GetMemoryStats().native_contexts_ == 3 &&
            second.GetMemoryStats().native_contexts_ == 3,
        "contexts did not share their V8 heap");

    /**
     * @brief An object from another context cannot carry its bindings into this one.
     */
    const auto firstObject = first.NewObject({
        {"value", 42}
    });
    bool       rejected    = false;
    try {
        second.Set("foreign", firstObject);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Check(rejected, "a JS object crossed a context boundary");

    /**
     * @brief Collect sibling native state even when GC was requested by the root context.
     */
    std::weak_ptr<Counter> wrapped;
    std::weak_ptr<int>     captured;
    first.BindClass<Counter>("Counter");
    first
        .Bind(
            "makeNative",
            [&] {
                auto node = std::make_shared<Counter>();
                wrapped   = node;
                return node;
            })
        .Bind("makeObject", [&] {
            auto state = std::make_shared<int>(42);
            captured   = state;
            return first.NewObject({
                {"read", [state] { return *state; }}
            });
        });
    first.Run("globalThis.node = makeNative(); globalThis.object = makeObject();");
    root->CollectGarbage();
    Check(!wrapped.expired() && !captured.expired(), "GC reclaimed reachable sibling resources");
    first.Run("node = null; object = null;");
    root->CollectGarbage();
    Check(
        wrapped.expired() && captured.expired() && first.GetMemoryStats().native_instances_ == 0,
        "GC did not release a sibling's native instance and callback capture");

    /**
     * @brief Promises execute in their own context and siblings outlive the original runtime.
     */
    first.Run("Promise.resolve(39).then(n => globalThis.promiseValue = n + marker);");
    CheckScript(first, "promiseValue === 41");
    CheckScript(second, "typeof promiseValue === 'undefined'");
    root.reset();
    second.CollectGarbage();
    CheckScript(first, "marker === 2 && promiseValue === 41");
    CheckScript(second, "marker === 3");
    rejected = false;
    try {
        static_cast<void>(rootObject.Get<int>("value"));
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Check(rejected, "a retained handle could still access a closed context");

    for (int iteration = 0; iteration < 24; ++iteration) {
        /**
         * @brief Leave a native wrapper rooted in each short-lived sibling until it closes.
         */
        auto transient = second.CreateContext();
        transient.BindClass<Counter>("Counter");
        transient.Run("globalThis.node = new Counter();");
    }
    second.CollectGarbage();
    Check(
        second.GetMemoryStats().native_contexts_ == 2 && Counter::GetLive() == 0,
        "closing transient siblings retained their contexts or native instances");
}

/**
 * @brief Observe uncaught script errors by context without altering exception propagation.
 */
void CheckExceptionHandler() {
    std::vector<ScriptException> reports;
    Interpreter                  interpreter;
    auto                         sibling = interpreter.CreateContext();
    interpreter.SetExceptionHandler(
        [&](const ScriptException& error) { reports.push_back(error); });

    /**
     * @brief Each operation must still report the original error to native callers.
     */
    const auto failsWith = [](auto&& operation, std::string_view expected) {
        try {
            operation();
        } catch (const std::runtime_error& error) {
            return std::string_view(error.what()).find(expected) != std::string_view::npos;
        }
        return false;
    };

    interpreter.Run(
        "globalThis.fail = function fail() {\n  throw new TypeError('bad node');\n};",
        "handlers.js");
    Check(
        failsWith(
            [&] { interpreter.Call<void>("fail"); }, "handlers.js:2: Uncaught TypeError: bad node"),
        "the observer changed the original exception text");
    Check(
        reports.size() == 1 && reports.back().message_.find("bad node") != std::string::npos &&
            reports.back().source_name_ == "handlers.js" && reports.back().line_ == 2 &&
            reports.back().column_ ==
                (interpreter.GetBackend() == XOS::Interpreter::Backend::QUICKJS ? 13 : 3) &&
            reports.back().stack_.find("fail") != std::string::npos &&
            reports.back().stack_.find("handlers.js:2:") != std::string::npos,
        "runtime exception diagnostics were incomplete");

    Check(
        failsWith([&] { interpreter.Run("\nconst = 1;", "broken.js"); }, "SyntaxError"),
        "syntax error did not reach the host");
    Check(
        reports.size() == 2 && reports.back().source_name_ == "broken.js" &&
            reports.back().line_ == 2,
        "syntax error did not reach its context observer");

    interpreter.Bind("hostFailure", [] { throw std::runtime_error("host failure"); });
    Check(
        failsWith([&] { interpreter.Run("hostFailure();", "host.js"); }, "host failure"),
        "native callback error did not propagate as a JavaScript exception");
    Check(
        reports.size() == 3 && reports.back().source_name_ == "host.js",
        "converted native callback error did not notify its context observer");

    interpreter.Bind("nestedFailure", [&] { interpreter.Run("throw 'nested error'"); });
    interpreter.Run("try { nestedFailure(); } catch (e) {}");
    Check(
        failsWith([&] { sibling.Run("throw 'sibling error'"); }, "sibling error") &&
            failsWith([&] { interpreter.Call<void>("missing"); }, "not callable") &&
            reports.size() == 3,
        "handled, sibling or host-only errors notified the wrong observer");

    const auto accessor = interpreter.EvaluateObject(
        "({ get node() { throw new Error('getter failure'); } })", "accessors.js");
    Check(
        failsWith([&] { static_cast<void>(accessor.Get<int>("node")); }, "getter failure") &&
            reports.size() == 4 && reports.back().source_name_ == "accessors.js",
        "property getter errors did not reach the exception observer");

    interpreter.Run("globalThis.stackReads = 0;");
    Check(
        failsWith(
            [&] {
                interpreter.Run(R"JS(
                  const failure = new Error('original error');
                  Object.defineProperty(failure, 'stack', {
                      get() { ++stackReads; throw new Error('secondary error'); },
                  });
                  throw failure;
              )JS");
            },
            "original error") &&
            interpreter.Get<int>("stackReads") == 0 && reports.size() == 5,
        "collecting the stack executed a script-defined getter");

    auto                     capture       = std::make_shared<int>(0);
    const std::weak_ptr<int> observerState = capture;
    int                      observerCalls = 0;
    interpreter.SetExceptionHandler([&, capture = std::move(capture)](const ScriptException&) {
        observerCalls = ++*capture;
        interpreter.SetExceptionHandler({});
        throw std::runtime_error("observer failure");
    });
    Check(
        failsWith(
            [&] { interpreter.Run("throw new Error('primary failure')"); }, "primary failure") &&
            failsWith([&] { interpreter.Run("throw new Error('after clear')"); }, "after clear") &&
            observerCalls == 1 && observerState.expired(),
        "replacing a failing observer changed script errors");
}

/**
 * @brief Verify typed binding behavior, native lifetimes and error propagation.
 */
void CheckBindings() {
    /**
     * @brief Observe the lifetime of a native object published directly by the host.
     */
    std::weak_ptr<Counter> existing;
    {
        Interpreter interpreter;

        /**
         * @brief Shared descriptor for native objects and JavaScript constructors.
         */
        Class<Counter> counter;
        counter.Constructor<int>().Method("add", &Counter::Add).Method("get", &Counter::Get);

        /**
         * @brief Existing native object also accessible from JavaScript.
         */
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

        /**
         * @brief Native script result and key lookup after V8 handles leave their scope.
         */
        const auto  result = interpreter.Evaluate("({sum: a.get() + b.get(), ids: [, BIG]})");
        const auto* ids    = result.Find("ids");
        Check(
            result.Find("sum") && result.Find("sum")->As<int>() == 11 && ids && ids->At(0) &&
                ids->At(0)->GetType() == XOS::Val::Type::NULL_VALUE && ids->At(1) &&
                ids->At(1)->As<std::uint64_t>() == std::numeric_limits<std::uint64_t>::max(),
            "unexpected evaluated object");

        /**
         * @brief Error includes the user-provided origin and actual line.
         */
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

        /**
         * @brief Duplicate globals must fail without replacing the original binding.
         */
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
    /**
     * @brief Runtime with a mixed object, two constructors and an existing native instance.
     */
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

    /**
     * @brief Handles retained for a global object and a script-created nested object.
     */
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

    /**
     * @brief Invalid registrations must leave the target property absent.
     */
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

    /**
     * @brief Object handle retained after its interpreter is destroyed by the host.
     */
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
    /**
     * @brief Nested data using a string map, vector and optional integer.
     */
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

    /**
     * @brief Binary data uses a view into a buffer with bytes outside the UTF-8 range.
     */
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
    /**
     * @brief Function received from JavaScript and retained after the binding returns.
     */
    std::optional<Object> callback;
    Interpreter           interpreter;
    interpreter.Bind("remember", [&](Object function) {
        callback = function;
        return function;
    });
    CheckScript(interpreter, "(() => { const f = x => x + 40; return remember(f) === f; })()");
    Check(callback && callback->IsCallable(), "JavaScript callback was not retained");
    Check(callback->Call<int>(2) == 42, "retained callback returned an unexpected value");

    /**
     * @brief Object with data, methods, and a method returning a new object.
     */
    auto object = interpreter.EvaluateObject(
        "({base: 30, add(x) { return this.base + x; }, clone() { return { base: this.base }; }})");
    Check(!object.IsCallable(), "plain object reported itself as callable");
    Check(object.CallMethod<int>("add", 12) == 42, "JavaScript method lost its receiver");
    Check(
        object.CallMethod<Object>("clone").GetValue<std::map<std::string, int>>().at("base") == 30,
        "returned object was not readable");

    /**
     * @brief Function receiving JavaScript objects directly without copying identity.
     */
    auto same = interpreter.EvaluateObject("(a, b) => a === b");
    Check(same.Call<bool>(object, object), "C++ arguments lost JavaScript object identity");
    Check(
        !same.Call<bool>(object, object.CallMethod<Object>("clone")),
        "different objects compared equal");
    interpreter.EvaluateObject("() => () => {}").Call<void>();
    Check(
        interpreter.EvaluateObject("() => x => x + 2").Call<Object>().Call<int>(40) == 42,
        "returned JavaScript function was not callable");

    /**
     * @brief Test a failed cross-isolate call without opening a foreign V8 handle.
     */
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
    /**
     * @brief Independent runtimes measured before constructing any native instances.
     */
    Interpreter interpreter;
    Interpreter other;
    const auto  baseline = interpreter.GetMemoryStats();
    Check(
        ((interpreter.GetBackend() == XOS::Interpreter::Backend::QUICKJS &&
          baseline.heap_limit_bytes_ == 0) ||
         baseline.heap_limit_bytes_ >= baseline.total_heap_bytes_) &&
            baseline.total_heap_bytes_ >= baseline.used_heap_bytes_ &&
            baseline.native_contexts_ != 0,
        "the interpreter returned inconsistent heap statistics");

    interpreter.BindClass<Counter>(
        "Counter",
        {
            {"get", &Counter::Get}
    });
    std::weak_ptr<int> capture;
    {
        /**
         * @brief Object retained by C++ with a callback that owns native state.
         */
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

    /**
     * @brief Binary allocations appear in the backend's memory accounting.
     */
    auto       buffer     = interpreter.EvaluateObject("new ArrayBuffer(1024 * 1024)");
    const auto withBuffer = interpreter.GetMemoryStats();
    Check(
        (interpreter.GetBackend() == XOS::Interpreter::Backend::QUICKJS
             ? withBuffer.total_heap_bytes_ >= collected.total_heap_bytes_ + 1024 * 1024
             : withBuffer.external_bytes_ >= collected.external_bytes_ + 1024 * 1024) &&
            buffer.Get<int>("byteLength") == 1024 * 1024,
        "ArrayBuffer allocation was absent from memory statistics");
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

/**
 * @brief Verify explicitly retained native wrappers preserve identity and release moved ownership.
 */
void CheckWrappedInstances() {
    int         releases = 0;
    Interpreter interpreter;
    Interpreter other;
    interpreter.BindClass<Counter, int>(
        "Counter",
        {
            {"add", &Counter::Add},
            {"get", &Counter::Get}
    });

    {
        /**
         * @brief Owned native object held first by the wrapped handle and then by a JS provider.
         */
        auto release = [&releases](Counter* counter) {
            delete counter;
            ++releases;
        };
        auto native  = std::unique_ptr<Counter, decltype(release)>(new Counter(40), release);
        auto wrapped = interpreter.Wrap(std::move(native));
        Check(!native, "Wrap did not take ownership of the unique pointer");

        auto provider = interpreter.NewObject({
            {"get", [wrapped]() -> const Object& { return wrapped; }}
        });
        interpreter.Set("provider", provider);
        CheckScript(interpreter, R"JS(
            (() => {
                const a = provider.get();
                const b = provider.get();
                return a === b && a instanceof Counter && a.add(2) === 42 && b.get() === 42;
            })()
        )JS");
        Check(
            interpreter.GetMemoryStats().native_instances_ == 1,
            "reusing a wrapper created new instances");

        bool rejected = false;
        try {
            other.Set("foreign", wrapped);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        Check(rejected, "Wrap allowed a handle to cross interpreter boundaries");
        interpreter.Set("provider", nullptr);
    }

    interpreter.CollectGarbage();
    interpreter.CollectGarbage();
    Check(
        releases == 1 && interpreter.GetMemoryStats().native_instances_ == 0,
        "the retained wrapper did not release its instance with the original deleter");

    bool rejected = false;
    try {
        static_cast<void>(interpreter.Wrap(std::shared_ptr<Counter>{}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Check(rejected, "Wrap accepted an empty native instance");
}

/**
 * @brief Pass registered instances directly through global, property and call bindings.
 */
void CheckDirectNativeBindings() {
    /**
     * @brief One shared native instance published and passed through several JS entry points.
     */
    const auto  native = std::make_shared<Counter>(40);
    Interpreter interpreter;
    interpreter.BindClass<Counter>(
        "Counter",
        {
            {"get", &Counter::Get}
    });
    interpreter.BindClass<Counter>("Existing", [&] { return native; });
    interpreter.Bind("native", native)
        .Bind(
            "host",
            {
                {"node", native}
    })
        .Bind("unwrap", [](std::shared_ptr<Counter> node) { return node; })
        .Bind("next", [value = 0]() mutable { return ++value; });

    /**
     * @brief The same instance can be assigned, grouped and passed to a JS function.
     */
    auto object = interpreter.NewObject({
        {"node", native}
    });
    object.Bind("bound", native).Set("assigned", native);
    interpreter.Set("object", object).Set("assigned", native);
    interpreter.Run("globalThis.sameNative = value => value === native;");
    Check(interpreter.Call<bool>("sameNative", native), "call argument changed native identity");
    CheckScript(interpreter, R"JS(
        native === host.node && native === object.node && native === object.bound &&
            native === object.assigned && native === assigned && native === unwrap(native) &&
            new Existing() === native && native.get() === 40
    )JS");
    CheckScript(interpreter, "next() === 1 && next() === 2");

    /**
     * @brief All typed result paths return native ownership without retaining JS handles.
     */
    using SharedCounter = std::shared_ptr<Counter>;
    const auto wrapper  = interpreter.Get<Object>("native");
    const auto getter   = interpreter.Evaluate<Object>("() => native");
    interpreter.Run("object.getNode = function() { return this.node; };");
    const auto handles = interpreter.GetMemoryStats().retained_object_handles_;
    Check(
        interpreter.Get<SharedCounter>("native") == native &&
            interpreter.Evaluate<SharedCounter>("native") == native &&
            interpreter.Call<SharedCounter>("unwrap", native) == native &&
            object.Get<SharedCounter>("node") == native &&
            wrapper.GetValue<SharedCounter>() == native && getter.Call<SharedCounter>() == native &&
            object.CallMethod<SharedCounter>("getNode") == native,
        "typed readback lost the original C++ instance");
    Check(
        !interpreter.Get<SharedCounter>("missing") &&
            !interpreter.Evaluate<SharedCounter>("null") &&
            !interpreter.Call<SharedCounter>("unwrap", nullptr),
        "typed native readback rejected a nullish value");
    Check(
        interpreter.GetMemoryStats().retained_object_handles_ == handles,
        "typed native readback retained a JS wrapper handle");

    bool rejected = false;
    try {
        static_cast<void>(interpreter.Evaluate<SharedCounter>("Object.create(Counter.prototype)"));
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Check(rejected, "typed native readback accepted a fabricated wrapper");

    {
        /**
         * @brief The extracted instance outlives the temporary JS wrapper.
         */
        const auto extracted = interpreter.Evaluate<SharedCounter>("new Counter()");
        interpreter.CollectGarbage();
        Check(
            interpreter.GetMemoryStats().native_instances_ == 1 && extracted &&
                extracted->Get() == 0,
            "native readback failed to keep the instance alive independently of its wrapper");
    }

    /**
     * @brief Assign unique ownership without retaining a C++ Object handle.
     */
    auto owned = std::make_unique<Counter>(42);
    interpreter.Set("temporary", std::move(owned));
    Check(!owned, "direct native assignment did not transfer unique ownership");
    CheckScript(interpreter, "temporary instanceof Counter && temporary.get() === 42");
    interpreter.Set("temporary", std::shared_ptr<Counter>{});
    CheckScript(interpreter, "temporary === null");
    interpreter.CollectGarbage();
    Check(
        interpreter.GetMemoryStats().native_instances_ == 1 && Counter::GetLive() == 1,
        "direct publication retained a temporary wrapper after GC");
}

/**
 * @brief Exercise DOM identity and release native ownership in both C++ and JS orders.
 */
void CheckSharedInstances() {
    /**
     * @brief The host owns the node and can receive the original instance back from JS.
     */
    auto                     node   = std::make_shared<Counter>(40);
    std::weak_ptr<Counter>   native = node;
    std::shared_ptr<Counter> saved;
    Interpreter              interpreter;
    interpreter
        .BindClass<Counter, int>(
            "Node",
            {
                {"get", &Counter::Get}
    })
        .Bind("getNode", [&] { return node; })
        .Bind("getSaved", [&] { return saved; })
        .Bind("saveNode", [&](std::shared_ptr<Counter> child) { saved = std::move(child); });

    CheckScript(interpreter, R"JS(
        (() => {
            globalThis.heldNode = getNode();
            heldNode.tag = 'retained';
            saveNode(heldNode);
            return heldNode === getNode() && heldNode === getSaved() &&
                   getSaved().tag === 'retained';
        })()
    )JS");
    Check(saved == node, "JS round-trip copied the host node");
    interpreter.CollectGarbage();
    CheckScript(interpreter, "heldNode === getNode() && heldNode === getSaved()");
    Check(interpreter.GetMemoryStats().native_instances_ == 1, "shared node has multiple wrappers");

    /*
     * A sibling can share the native node but must keep its own wrapper and JS properties.
     */
    {
        /**
         * @brief Another context on the same heap with access to the same native owner.
         */
        auto sibling = interpreter.CreateContext();
        sibling.BindClass<Counter>("Node").Bind("getNode", [&] { return node; });
        CheckScript(sibling, R"JS(
            globalThis.peer = getNode();
            peer === getNode() && peer.tag === undefined && (peer.tag = 'sibling') === 'sibling'
        )JS");
        sibling.CollectGarbage();
        CheckScript(sibling, "peer === getNode() && peer.tag === 'sibling'");
        CheckScript(interpreter, "heldNode === getSaved() && heldNode.tag === 'retained'");
        Check(
            sibling.Get<std::shared_ptr<Counter>>("peer") == node,
            "a sibling context copied the native instance");
    }

    node.reset();
    saved.reset();
    interpreter.CollectGarbage();
    Check(!native.expired(), "the JS reference did not keep the shared native node alive");
    CheckScript(interpreter, "getNode() === null && getSaved() === null && heldNode.get() === 40");
    CheckScript(interpreter, "saveNode(heldNode); heldNode === getSaved()");
    interpreter.Run("heldNode = null;");
    interpreter.CollectGarbage();
    Check(
        interpreter.GetMemoryStats().native_instances_ == 0,
        "host ownership retained the JS wrapper");
    Check(
        saved && saved->Get() == 40, "the host lost its shared node after wrapper collection");

    /*
     * A fresh wrapper for the surviving native owner has no properties from the collected one.
     */
    CheckScript(interpreter, R"JS(
        (() => {
            const again = getSaved();
            return again === getSaved() && again.get() === 40 && again.tag === undefined;
        })()
    )JS");
    interpreter.CollectGarbage();
    saved.reset();
    Check(native.expired(), "native node leaked after both sides released it");

    /**
     * @brief Another node loses both references before the next V8 GC.
     */
    node   = std::make_shared<Counter>(20);
    native = node;
    interpreter.Run("getNode();");
    node.reset();
    interpreter.CollectGarbage();
    Check(
        native.expired() && interpreter.GetMemoryStats().native_instances_ == 0,
        "unreachable JS wrapper retained a native node after GC");
}

/**
 * @brief Preserve JS expandos between lookups using only a host-owned handle.
 * @throws std::runtime_error If identity changes or either side survives the final collection.
 */
void CheckPinnedNode() {
    /**
     * @brief One native node and a weak witness for its destructor.
     */
    auto                         node = std::make_shared<Counter>(40);
    const std::weak_ptr<Counter> lifetime(node);
    Interpreter                  js;
    js.BindClass<Counter>("Node").Bind("getNode", [&] { return node; });
    js.Run("globalThis.keys = new WeakMap();");
    {
        /**
         * @brief The only strong root for the wrapper between the two scripts.
         */
        const auto handle = js.Wrap(node);
        js.Run(R"JS(
            (() => {
                const element = getNode();
                element.extra = { owner: element, value: 42 };
                keys.set(element, 'original');
            })()
        )JS");
        js.CollectGarbage();
        CheckScript(js, R"JS(
            (() => {
                const element = getNode();
                return element === getNode() && keys.get(element) === 'original' &&
                       element.extra.owner === element && element.extra.value === 42;
            })()
        )JS");
        node.reset();
        js.CollectGarbage();
        Check(
            !lifetime.expired() && handle.Get<Object>("extra").Get<int>("value") == 42,
            "the host handle did not retain the original node and its JS properties");
    }
    js.CollectGarbage();

    /**
     * @brief The WeakMap and the cycle through extra must not retain the native node.
     */
    const auto stats = js.GetMemoryStats();
    Check(
        lifetime.expired() && stats.native_instances_ == 0 && stats.retained_object_handles_ == 0,
        "the node or its cyclic wrapper survived release of the last handle");
}

/**
 * @brief Release temporary native instances inside a single long-running script.
 */
void CheckTemporaryInstances() {
    Interpreter interpreter;
    interpreter.BindClass<Counter>(
        "Counter",
        {
            {"get", &Counter::Get}
    });
    interpreter.Bind("makeCounter", [] { return std::make_shared<Counter>(); })
        .Bind("collect", [&] { interpreter.CollectGarbage(); })
        .Bind("liveCounters", &Counter::GetLive);

    CheckScript(interpreter, R"JS(
        (() => {
            const retained = makeCounter();
            function allocateBatch() {
                for (let i = 0; i < 20000; ++i) {
                    if (i % 4 === 0) {
                        const element = makeCounter();
                        element.extra = { owner: element, index: i };
                    } else if (i % 2 === 0) {
                        void makeCounter();
                    } else {
                        void new Counter();
                    }
                }
            }
            for (let batch = 0; batch < 5; ++batch) {
                /*
                 * Pop the batch frame before collection so its last local is no longer a root.
                 */
                allocateBatch();
                collect();

                /*
                 * A new wrapper gives native releases a safe point after GC.
                 */
                void new Counter();
                if (liveCounters() !== 2) return false;
            }
            return retained.get() === 0;
        })()
    )JS");
    interpreter.CollectGarbage();
    Check(
        Counter::GetLive() == 0 && interpreter.GetMemoryStats().native_instances_ == 0,
        "temporary native instances or wrappers survived GC");
}

/**
 * @brief Release live wrappers and callback captures on repeated isolate shutdown.
 */
void CheckNativeTeardown() {
    for (int iteration = 0; iteration < 12; ++iteration) {
        /**
         * @brief Track the ownership held by each side when the isolate shuts down.
         */
        std::optional<Object>    retained;
        std::shared_ptr<Counter> extracted;
        std::weak_ptr<Counter>   wrapped;
        std::weak_ptr<int>       captured;
        {
            Interpreter interpreter;
            auto        callbackState = std::make_shared<int>(iteration);
            captured                  = callbackState;
            interpreter.BindClass<Counter>("Counter");
            interpreter
                .Bind(
                    "make",
                    [&] {
                        auto node = std::make_shared<Counter>();
                        wrapped   = node;
                        return node;
                    })
                .Bind("index", [callbackState] { return *callbackState; });
            retained  = interpreter.Call<Object>("make");
            extracted = interpreter.Evaluate<std::shared_ptr<Counter>>("new Counter()");
            Check(
                !wrapped.expired() && Counter::GetLive() == 2, "teardown test missed a live node");
        }
        Check(
            wrapped.expired() && captured.expired() && Counter::GetLive() == 1 && extracted &&
                extracted->Get() == 0,
            "isolate shutdown retained a wrapper, a capture or an unowned native instance");
        retained.reset();
        extracted.reset();
        Check(Counter::GetLive() == 0, "native instance survived after its last owner reset");
    }
}

/**
 * @brief Exercise opt-in borrowing, expiration and promotion to shared ownership.
 */
void CheckBorrowedInstances() {
    std::optional<Counter>   storage;
    auto                     node = std::make_shared<Counter>(40);
    std::shared_ptr<Counter> saved;
    Interpreter              interpreter;
    interpreter
        .BindClass<Counter, int>(
            "Node",
            {
                {"get", &Counter::Get}
    })
        .BindClass<Counter, int>("OtherNode", {{"get", &Counter::Get}})
        .Bind("getNode", [&] { return std::weak_ptr<Counter>(node); })
        .Bind("shareNode", [&] { return node; })
        .Bind("saveNode", [&](std::shared_ptr<Counter> value) { saved = std::move(value); })
        .Bind("getSaved", [&] { return std::weak_ptr<Counter>(saved); });

    CheckScript(interpreter, R"JS(
        (() => {
            globalThis.heldNode = getNode();
            heldNode.tag = 'retained';
            saveNode(heldNode);
            return heldNode instanceof Node && heldNode === getNode() &&
                   heldNode === getSaved() && getSaved().tag === 'retained';
        })()
    )JS");
    Check(saved == node, "JS to C++ conversion did not return the original native node");
    interpreter.CollectGarbage();
    CheckScript(interpreter, "heldNode === getNode() && heldNode.get() === 40");

    /**
     * @brief Drop the JS reference while the native host deliberately keeps its node alive.
     */
    interpreter.Run("heldNode = null;");
    interpreter.CollectGarbage();
    Check(
        interpreter.GetMemoryStats().native_instances_ == 0,
        "the native owner kept an unreachable JS wrapper alive");
    CheckScript(
        interpreter,
        "globalThis.heldNode = getNode(); heldNode.get() === 40 && heldNode.tag === undefined");

    const std::weak_ptr<Counter> native = node;
    node.reset();
    saved.reset();
    Check(native.expired(), "a borrowed JS wrapper retained ownership of a host node");
    CheckScript(interpreter, R"JS(
        (() => {
            if (getNode() !== null || getSaved() !== null) return false;
            for (const operation of [() => heldNode.get(), () => saveNode(heldNode)]) {
                try { operation(); } catch (e) {
                    if (!e.message.includes('expired')) return false;
                    continue;
                }
                return false;
            }
            return true;
        })()
    )JS");
    interpreter.Run("heldNode = null;");
    interpreter.CollectGarbage();
    Check(interpreter.GetMemoryStats().native_instances_ == 0, "the expired wrapper survived GC");

    CheckScript(interpreter, R"JS(
        (() => {
            const alias = new OtherNode(9);
            saveNode(alias);
            if (alias !== getSaved() || alias.get() !== 9) return false;
            saveNode(null);
            for (const fake of [Object.create(Node.prototype), Reflect.construct(Object, [], Node)]) {
                try { saveNode(fake); } catch (e) { continue; }
                return false;
            }
            return true;
        })()
    )JS");
    interpreter.CollectGarbage();
    Check(Counter::GetLive() == 0, "a JS-created or expired native instance leaked");

    /**
     * @brief Reuse native storage under a different control block while the old JS object is live.
     */
    const auto reuseStorage = [&] {
        return std::shared_ptr<Counter>(
            &storage.emplace(8), [&storage](Counter*) { storage.reset(); });
    };
    node = reuseStorage();
    interpreter.Run("globalThis.oldNode = getNode();");
    node.reset();
    node = reuseStorage();
    CheckScript(interpreter, "oldNode !== getNode() && getNode().get() === 8");
    CheckScript(interpreter, R"JS(
        (() => {
            try { oldNode.get(); } catch (e) { return e.message.includes('expired'); }
            return false;
        })()
    )JS");
    node.reset();
    interpreter.Run("oldNode = null;");
    interpreter.CollectGarbage();
    Check(
        interpreter.GetMemoryStats().native_instances_ == 0 && Counter::GetLive() == 0,
        "address reuse left a cached native wrapper alive");

    node                                  = std::make_shared<Counter>(42);
    const std::weak_ptr<Counter> promoted = node;
    CheckScript(interpreter, "globalThis.heldNode = getNode(); heldNode === shareNode()");
    node.reset();
    interpreter.CollectGarbage();
    CheckScript(interpreter, "heldNode.get() === 42");
    interpreter.Run("heldNode = null;");
    interpreter.CollectGarbage();
    Check(
        promoted.expired() && interpreter.GetMemoryStats().native_instances_ == 0,
        "a promoted wrapper retained the native node after collection");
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
        CheckSharedContexts();
        CheckExceptionHandler();
        CheckBindings();
        CheckSimpleBindings();
        CheckTypedData();
        XOS::Interpreter::Test::CheckJsonConversions();
        XOS::Interpreter::Test::CheckHostWorkflow();
        XOS::Interpreter::Test::CheckHostApi();
        CheckGlobalOperations();
        CheckLargeTransfers();
        CheckObjectCalls();
        CheckGarbageCollection();
        CheckReturnedInstances();
        CheckWrappedInstances();
        CheckDirectNativeBindings();
        CheckSharedInstances();
        CheckPinnedNode();
        CheckTemporaryInstances();
        CheckNativeTeardown();
        CheckBorrowedInstances();
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
