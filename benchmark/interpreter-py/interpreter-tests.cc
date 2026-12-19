/**
 * @file interpreter-tests.cc
 * @brief Verifies the embedding API from a host with no Python SDK include path.
 */

#include <components/interpreter-py/interpreter.h>

#include <atomic>
#include <climits>
#include <iostream>
#include <thread>

#ifdef PY_VERSION_HEX
#error The embedding API must not include Python.h
#endif

namespace XOS::Python::Test {

/**
 * @brief Verify reachability and destruction across Python and native owners.
 * @throws std::exception On a failed lifetime invariant.
 */
void CheckCycles();

namespace {

static_assert(sizeof(Object) == sizeof(void*));

/**
 * @brief Report a failed contract even in optimized builds.
 * @param success Condition being tested.
 * @param message Diagnostic on failure.
 * @throws std::runtime_error If the condition is false.
 */
void Check(bool success, const char* message) {
    if (!success) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Verify that an invalid host operation is rejected.
 * @param operation Synchronous operation expected to throw.
 * @throws std::runtime_error On unexpected success.
 */
template <class F>
void ExpectFailure(F&& operation) {
    try {
        operation();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error("invalid input was accepted");
}

/**
 * @brief Exercise both direct and runtime function pointer bindings.
 * @param a First bounded operand.
 * @param b Second bounded operand.
 * @return Sum widened before addition.
 */
long long Add(int a, int b) noexcept {
    return static_cast<long long>(a) + b;
}

/**
 * @brief Noncopyable native receiver used to verify identity and property access.
 */
struct Counter final {
    /**
     * @brief Construct in place from a Python integer.
     * @param start Initial reading.
     */
    explicit Counter(int start) : value_(start) {
    }

    /**
     * @brief Prohibit copying a live counter.
     * @param other Unused source.
     */
    Counter(const Counter& other) = delete;

    /**
     * @brief Update the live reading.
     * @param amount Small increment.
     * @return New reading.
     */
    int Add(int amount) noexcept {
        return value_ += amount;
    }

    /**
     * @brief Observe a const method invocation.
     * @return Current reading.
     */
    int Get() const noexcept {
        return value_;
    }

    /**
     * @brief Validate a property assignment before changing the host state.
     * @param value New reading no greater than the limit.
     * @throws std::out_of_range If the reading exceeds the limit.
     */
    void Set(int value) {
        if (value > limit_) {
            throw std::out_of_range("reading exceeds limit");
        }
        value_ = value;
    }

    /**
     * @brief Live reading, immutable limit and owned UTF-8 label.
     */
    int         value_;
    const int   limit_ = 50;
    std::string label_;
};

/**
 * @brief Check typed calls, name replacement, object operations and independent globals.
 * @param py Persistent Python namespace.
 * @throws std::exception On a binding contract failure.
 */
void CheckCalls(Interpreter& py) {
    /*
     * Exercise compile-time targets, runtime pointers and move-only captured state.
     */
    py.Bind<&Add>("add")
        .Bind("runtime_add", &Add)
        .Bind("base", 40)
        .Bind("bump", [count = std::make_unique<int>(0)]() mutable { return ++*count; });
    py.Module("native").Bind<&Add>("plus").Bind("two", 2);
    py.Run(R"PY(
assert add(1, 2) == runtime_add(2, 1) == 3
assert bump() == 1 and bump() == 2
def answer(x):
    return native.plus(x, native.two)
)PY");
    const auto answer = py.GetFunction<int>("answer");
    const auto target = py.Get("answer");
    py.Bind("answer", nullptr);
    Check(py.Get("answer").IsNone() && answer(40) == 42, "cached function lost");
    ExpectFailure([&] { static_cast<void>(py.GetFunction<int>("answer")); });
    {
        const Lock lock;
        Check(target.CallLocked<int>(lock, 5) == 7, "locked call");
    }

    /*
     * Test all compiled numeric families, arity boundaries and the mixed-type fallback.
     */
    const auto     sum = py.Evaluate("lambda *args: sum(args)");
    const unsigned two = 2;
    Check(sum.Call<int>() == 0 && sum.Call<unsigned>(two, 40U) == 42, "integer calls");
    Check(sum.Call<std::uint64_t>(UINT64_MAX) == UINT64_MAX, "unsigned scalar call");
    Check(sum.Call<std::int64_t>(INT64_MIN) == INT64_MIN, "signed scalar call");
    Check(sum.Call<float>(20.0f, 21.0f, 1.0f) == 42.0f, "float call");
    Check(sum.Call<double>(20.0, 20.0, 1.0, 1.0) == 42.0, "double call");
    Check(
        sum.Call<int>(10, 10, 10, 10, 2) == 42 && sum.Call<double>(1, 41.0) == 42, "generic calls");
    ExpectFailure([&] { sum.Call<int>(INT_MAX, 1); });
    ExpectFailure([&] { target.Call<int>(); });

    /*
     * The same code should execute against the globals of the selected context.
     */
    const auto  code = py.Compile("base += 1");
    Interpreter other;
    other.Bind("base", 1);
    other.Run(code);
    py.Run(code);
    py.Run(code);
    Check(py.Get<int>("base") == 42 && other.Get<int>("base") == 2, "context isolation");
    py.RunFile(XOS_PYTHON_TEST_FILE);
    Check(
        py.Get<int>("file_result") == 45 &&
            py.Get<std::string>("file_name") == XOS_PYTHON_TEST_FILE,
        "script file namespace");
    Check(py.Import("math").CallMethod<double>("sqrt", 81) == 9, "module import");
    Check(py.Import("os.path").Get<std::string>("__name__").size() > 0, "submodule import");

    /*
     * Item writes, copies and moves must all preserve object identity.
     */
    auto dict  = py.Evaluate("{'items': [1, 2]}");
    auto alias = dict;
    auto moved = std::move(alias);
    ExpectFailure([&] { static_cast<void>(alias.Item("items")); });
    moved.Item("items").SetItem(1, 7).CallMethod<void>("append", 9);
    Check(
        dict.Is(moved) && dict.Item<std::vector<int>>("items") == std::vector{1, 7, 9},
        "object identity");
    ExpectFailure([&] { py.Run(dict); });
    ExpectFailure([&] { py.Run(std::string_view("x=1\0y=2", 7)); });
    ExpectFailure([&] { py.Run("if broken syntax:", "invalid.py"); });
    ExpectFailure([&] { py.Bind("bad", static_cast<int (*)()>(nullptr)); });
}

/**
 * @brief Check strict scalar conversion, zero-copy inputs and nested owned data.
 * @param py Persistent namespace.
 * @throws std::exception On a value conversion failure.
 */
void CheckData(Interpreter& py) {
    using Rows = std::map<std::string, std::vector<std::optional<int>>>;
    /*
     * Typed containers cross the boundary in both directions with no JSON conversion.
     */
    const Rows rows{
        {"x", {1, std::nullopt, -2}},
        {"y",                    {}}
    };
    py.Bind("rows", rows)
        .Bind("echo", [](const Rows& value) { return value; })
        .Bind("weights", [](double a, double b, double c) { return a + 2 * b + 3 * c; })
        .Bind("last", [](unsigned, unsigned, unsigned, unsigned tail) { return tail; })
        .Bind("text", [](std::string_view value) { return value; })
        .Bind("size", [](std::span<const std::byte> bytes) { return bytes.size(); })
        .Bind("small", [](std::uint8_t value) { return value; })
        .Bind("flag", [](bool value) { return value; })
        .Bind("max_unsigned", UINT64_MAX)
        .Bind("min_signed", INT64_MIN)
        .Bind("pair", std::pair{4, std::string("hello")});
    Check(py.Evaluate<Rows>("echo(rows)") == rows, "nested conversion");
    Check(
        py.Get<std::uint64_t>("max_unsigned") == UINT64_MAX &&
            py.Get<std::int64_t>("min_signed") == INT64_MIN,
        "64-bit integer range");
    Check(
        py.Get<std::tuple<int, std::string>>("pair") == std::tuple{4, std::string("hello")},
        "tuple conversion");
    const std::vector<std::byte> bytes{std::byte{0}, std::byte{255}};
    py.Bind("data", bytes);
    Check(py.Get<std::vector<std::byte>>("data") == bytes, "binary conversion");
    py.Run(R"PY(
assert text("猫\0a") == "猫\0a"
assert size(data) == 2 and data == b"\0\xff"
assert flag(False) is False and small(255) == 255
assert weights(1, 2.5, 12) == 42 and last(1, 2, 3, 42) == 42
for bad, error in [(lambda: small(-1), OverflowError), (lambda: small(256), OverflowError),
                   (lambda: weights(1, True, 2), TypeError),
                   (lambda: last(1, 2, 3, -1), OverflowError),
                   (lambda: flag(1), TypeError), (lambda: small(True), TypeError),
                   (lambda: add(2.5, 1), TypeError), (lambda: add(1), TypeError),
                   (lambda: add(a=1, b=2), TypeError), (lambda: size('bad'), TypeError)]:
    try:
        bad()
    except error:
        continue
    raise AssertionError("invalid conversion succeeded")
)PY");
    ExpectFailure([&] { py.Evaluate<int>("1 << 100"); });
    ExpectFailure([&] { py.Evaluate<float>("1e200"); });
    ExpectFailure([&] { py.Evaluate<std::array<int, 2>>("[1]"); });
}

/**
 * @brief Verify method binding, live properties and strict receiver checks.
 * @param py Persistent namespace.
 * @throws std::exception On a receiver or lifetime failure.
 */
void CheckClasses(Interpreter& py) {
    /*
     * Methods, constructor and existing objects all use the same C++ type.
     */
    auto counter = py.BindClass<Counter, int>("Counter");
    counter.Method<&Counter::Add>("add")
        .Method<&Counter::Get>("get")
        .Method<&Counter::Add>("__call__")
        .Property<&Counter::Get, &Counter::Set>("reading")
        .Property<&Counter::Get>("snapshot")
        .Property<&Counter::value_>("value")
        .Property<&Counter::limit_>("limit")
        .Property<&Counter::label_>("label")
        .StaticMethod<&Add>("sum");
    auto host   = std::make_shared<Counter>(10);
    auto object = counter.Wrap(host);
    py.Bind("shared", object)
        .Bind("same", object)
        .Bind("read", [](const std::shared_ptr<Counter>& instance) { return instance->Get(); });
    py.Run(R"PY(
assert shared is same and isinstance(shared, Counter)
shared.value = 40
shared.label = '计数'
assert shared.add(2) == shared.get() == read(shared) == 42
assert Counter.sum(1, 2) == 3 and shared.sum(1, 2) == 3
item = Counter(7)
assert item.limit == 50 and item.add(2) == 9
item.reading = 40
assert item(2) == item.reading == item.snapshot == 42
try:
    item.reading = 100
except IndexError:
    assert item.value == 42
else:
    raise AssertionError("setter validation bypassed")
for bad in [lambda: Counter.add(object(), 1), lambda: Counter.__new__(dict, 2),
            lambda: setattr(item, 'limit', 3), lambda: setattr(item, 'value', 'bad'),
            lambda: setattr(item, 'snapshot', 0),
            lambda: read(3), lambda: read(None), lambda: Counter()]:
    try:
        bad()
    except (TypeError, AttributeError):
        continue
    raise AssertionError("invalid class access succeeded")
)PY");
    Check(host->value_ == 42 && host->label_ == "计数", "live fields");
    Check(object.As<std::shared_ptr<Counter>>() == host, "native identity");
    Check(object.Set("value", 5).Get<int>("value") == 5, "host property access");
    Check(py.Call("Counter", 3).CallMethod<int>("add", 4) == 7, "host construction");
    const std::weak_ptr<Counter> weak = py.Get<std::shared_ptr<Counter>>("item");
    py.Run("del item");
    py.CollectGarbage();
    Check(weak.expired(), "native instance leaked");
}

/**
 * @brief Verify nested imports, package ownership, class metadata and dynamic signatures.
 * @param py Independent observer of the shared import cache.
 * @throws std::exception On any registration, call or cleanup failure.
 */
void CheckPackages(Interpreter& py) {
    /*
     * Use a second context to exercise cross-context imports and cleanup.
     */
    {
        Interpreter owner;
        auto        tools   = owner.Package("pet_native.tools");
        auto        counter = tools.BindClass<Counter, int>("Counter");
        counter.Method<&Counter::Add>("add").Property<&Counter::value_>("value");
        tools.Bind<&Add>("add").Bind("limit", 42);
        auto restricted = owner.Package("pet_native").BindClass<Counter>("Service");
        restricted.Method<&Counter::Get>("get");
        tools.Bind("service", restricted.Wrap(std::make_shared<Counter>(12)));
        tools.Bind("read_service", tools.Get("service"), [](const Object& receiver) {
            return receiver.CallMethod<int>("get");
        });
        tools.Bind("total", [](const Arguments& args) {
            int sum = 0;
            for (std::size_t i = 0; i < args.Size(); ++i) {
                sum += args.Get<int>(i);
            }
            return sum;
        });
        tools.Bind("scale", [offset = 2](const Arguments& args) {
            const int input = args.Get<int>(0, "value");
            return input * args.GetOr<int>(1, "factor", 2) + offset;
        });
        tools.Bind("named", [](int prefix, const Arguments& args) {
            return prefix + args.Keywords().Item<int>("extra");
        });
        Check(owner.Package("pet_native.tools").Is(tools), "reopened package identity");
        Check(py.Import("pet_native.tools").Is(tools), "qualified import");
        ExpectFailure([&] { static_cast<void>(py.Package("pet_native")); });
        ExpectFailure([&] { static_cast<void>(owner.Package("sys")); });
        ExpectFailure([&] { static_cast<void>(owner.Package("pet_native.tools.add")); });
        ExpectFailure([&] { static_cast<void>(owner.Package("bad..path")); });
        py.Run(R"PY(
import pet_native.tools
from pet_native.tools import Counter, limit, service, total, scale, named
assert Counter.__module__ == 'pet_native.tools'
assert Counter(40).add(2) == limit == 42
assert isinstance(service, pet_native.Service) and service.get() == 12
assert pet_native.tools.read_service() == 12
assert total() == 0 and total(3, 4, 5) == 12
assert scale(value=20) == 42 and scale(8, factor=5) == 42
assert named(40, extra=2) == 42
for bad in [lambda: scale(), lambda: scale(1, value=3), lambda: named(extra=1),
            lambda: pet_native.Service()]:
    try:
        bad()
    except TypeError:
        continue
    raise AssertionError("invalid package call succeeded")
def describe(value, *, flag=False, label=""):
    return (value, flag, label)
)PY");
        auto keywords = Object::Dict();
        keywords.SetItem("flag", true).SetItem("label", "host");
        auto positional = Object::From(std::tuple{42});
        auto result =
            py.Get("describe").CallWith<std::tuple<int, bool, std::string>>(positional, keywords);
        Check(result == std::tuple{42, true, std::string("host")}, "mixed keyword call");
        ExpectFailure([&] { py.Get("describe").CallWith<void>(42, keywords); });
        ExpectFailure([&] { py.Get("describe").CallWith<void>(positional, 1); });
        static_cast<void>(owner.Package("pet_replaced"));
        py.Run("import sys\nsys.modules['pet_replaced'] = sys");
    }

    /*
     * Explicitly imported handles outlive the registration. Unrelated replacements
     * survive teardown, and unmodified owned entries disappear from the import cache.
     */
    py.Run(R"PY(
assert 'pet_native' not in sys.modules and 'pet_native.tools' not in sys.modules
assert pet_native.tools.add(1, 2) == 3
assert sys.modules.pop('pet_replaced') is sys
)PY");
}

/**
 * @brief Check tracebacks, exception identity, reentrant callbacks and recovery.
 * @param py Persistent namespace.
 * @throws std::exception On a diagnostic failure.
 */
void CheckErrors(Interpreter& py) {
    py.Bind("fail", [] {
          throw std::runtime_error("host failure");
      }).Bind("invoke", [](const Object& fn) { return fn.Call(); });
    py.Run(R"PY(
try:
    fail()
except RuntimeError as error:
    assert str(error) == "host failure"
else:
    raise AssertionError("native exception swallowed")
sentinel = KeyError("nested")
def raise_nested():
    raise sentinel
try:
    invoke(raise_nested)
except KeyError as error:
    assert error is sentinel
else:
    raise AssertionError("nested exception lost")
assert invoke(lambda: 42) == 42
)PY");
    try {
        py.Run("raise ValueError('diagnostic')", "fixture.py");
        throw std::runtime_error("Python exception swallowed");
    } catch (const Error& error) {
        const std::string_view trace = error.what();
        Check(
            error.Type() == "ValueError" && trace.find("fixture.py") != trace.npos &&
                trace.find("diagnostic") != trace.npos,
            "traceback");
    }
    Check(py.Evaluate<int>("6 * 7") == 42, "stale exception");
}

/**
 * @brief Retain functions after context destruction and invoke them from host threads.
 * @throws std::exception On lifetime or lock failures.
 */
void CheckLifetime() {
    /*
     * The cached function owns all references needed for calls after context destruction.
     */
    const auto function = [] {
        Interpreter py;
        py.Bind("native", [factor = 2](int x) { return factor * x; });
        py.Run("def twice(x): return native(x)");
        return py.GetFunction<int>("twice");
    }();
    std::atomic<int> count = 0;
    auto             work  = [&] {
        const Lock lock;
        for (int index = 0; index < 100; ++index) {
            count += function(21) == 42;
        }
    };
    std::thread first(work);
    std::thread second(work);
    first.join();
    second.join();
    Check(count == 200, "cross-thread call");
}

}

/**
 * @brief Execute host API tests with one shared context and independent lifetime probes.
 * @throws std::exception On the first failed invariant.
 */
void RunTests() {
    Interpreter py;
    CheckCalls(py);
    CheckData(py);
    CheckClasses(py);
    CheckPackages(py);
    CheckErrors(py);
    CheckLifetime();
    CheckCycles();
}

}

/**
 * @brief Run the public binding contract suite.
 * @return Zero on success, one after printing a diagnostic on failure.
 */
int main() {
    try {
        XOS::Python::Test::RunTests();
        std::cout << "Python binding tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
