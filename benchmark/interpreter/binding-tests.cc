/**
 * @file binding-tests.cc
 * @brief Checks optional console and performance bindings through their startup entry points.
 */

#include <components/interpreter-binding/console/console.h>
#include <components/interpreter-binding/interpreter-binding.h>
#include <components/interpreter-binding/performance/performance.h>
#include <components/interpreter/interpreter.h>

#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace XOS::InterpreterBinding {

namespace {

/**
 * @brief Expression for checking that a second context has an independent timeline.
 */
constexpr char kEmptyTimeline[] = "performance.getEntries().length === 0";

/**
 * @brief Diagnostics for ordering, context isolation, endpoints and clearing.
 */
constexpr char kTimingOrderError[] =
    "timing records lost order, mark resolution or snapshot isolation";
constexpr char kTimingIsolationError[] = "timing records leaked to another context";
constexpr char kTimingEndpointsError[] = "measure endpoints, options or monotonic defaults";
constexpr char kTimingClearError[] =
    "invalid calls recorded entries or selective clearing changed unrelated records";

/**
 * @brief Set up repeated marks and check ordering and detail snapshots.
 */
constexpr std::string_view kTimingOrderScript = R"js(
    (() => {
        const p = performance;
        const {mark, measure, getEntries} = p;
        const detail = {items: [42]};
        const first = mark('step', {startTime: 9, detail});
        if (first.entryType !== 'mark' || first.duration !== 0 || first.name !== 'step' ||
            first.startTime !== 9 || first.detail.items[0] !== 42) return false;
        first.detail.items[0] = 0;
        detail.items[0] = -1;
        mark('step', {startTime: 2});
        mark('end', {startTime: 7});
        const span = measure('step', 'step', 'end');
        if (span.startTime !== 2 || span.duration !== 5 || span.entryType !== 'measure' ||
            span.detail !== null) return false;
        const all = getEntries();
        if (all.map(e => e.startTime).join() !== '2,2,7,9' ||
            all.map(e => e.entryType).join() !== 'mark,measure,mark,mark' ||
            all[3].detail.items[0] !== 42) return false;
        all[3].detail.items[0] = 99;
        return p.getEntriesByName('step').length === 3 &&
            p.getEntriesByName('step', 'mark')[1].detail.items[0] === 42 &&
            p.getEntriesByType('measure').length === 1 &&
            p.getEntriesByType('unknown').length === 0;
    })()
)js";

/**
 * @brief Resolve numeric and named endpoints against the marks created above.
 */
constexpr std::string_view kTimingEndpointsScript = R"js(
    (() => {
        const p = performance;
        const a = p.measure('a', {start: 'step', duration: 4, detail: false});
        const b = p.measure('b', {end: 'end', duration: 3});
        const c = p.measure('c', {start: 1, end: 3});
        const d = p.measure('d', undefined, 'end');
        const now = p.mark('now');
        const elapsed = p.measure('elapsed', 'now');
        const total = p.measure('total');
        return a.startTime === 2 && a.duration === 4 && a.detail === false &&
            b.startTime === 4 && b.duration === 3 && c.startTime === 1 && c.duration === 2 &&
            d.startTime === 0 && d.duration === 7 && elapsed.startTime === now.startTime &&
            elapsed.duration >= 0 && total.startTime === 0 && total.duration <= p.now();
    })()
)js";

/**
 * @brief Verify failed calls and selective removal preserve unrelated entries.
 */
constexpr std::string_view kTimingClearScript = R"js(
    (() => {
        const p = performance;
        if (p.clearMarks('step') !== undefined || p.getEntriesByName('step').length !== 1 ||
            p.getEntriesByName('end').length !== 1) return false;
        const before = p.getEntries().length;
        for (const bad of [
            () => p.mark(), () => p.mark('x', {startTime: -1}), () => p.mark('x', 1),
            () => p.measure('x', 'step'), () => p.measure('x', 'end', 'missing'),
            () => p.measure('x', {start: 0, end: 1, duration: 1}),
            () => p.measure('x', {start: -1}), () => p.measure('x', {duration: 2}),
            () => p.measure('x', {end: 1, duration: 2}),
            () => p.measure('x', {start: 0}, 'end')
        ]) {
            try { bad(); return false; } catch {}
        }
        if (p.getEntries().length !== before || p.clearMeasures('step') !== undefined ||
            p.getEntriesByName('step').length || !p.getEntriesByType('measure').length)
            return false;
        p.mark(''); p.mark('a\0b'); p.clearMarks('');
        if (p.getEntriesByName('a\0b').length !== 1 || p.getEntriesByName('').length)
            return false;
        p.clearMeasures();
        if (p.getEntriesByType('measure').length || !p.getEntries().length) return false;
        p.clearMarks();
        return p.getEntries().length === 0;
    })()
)js";

/**
 * @brief Records a failed check in the test runner.
 * @param condition True when the extension behaved as expected.
 * @param message Failure reported by the test runner.
 * @throws std::runtime_error If the condition is false.
 */
void Check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Verify argument handling, preserved console methods and context-local output.
 */
void CheckConsole() {
    /**
     * @brief Output captured from the installed sink.
     */
    std::vector<std::pair<std::string, std::string>> lines;

    /**
     * @brief Independent contexts, with the console extension installed only in the first.
     */
    Interpreter::Interpreter interpreter;
    auto                     sibling = interpreter.CreateContext();
    interpreter.Run("const originalTime = globalThis.console.time;");
    const auto support =
        Console::Install(interpreter, [&](std::string_view level, std::string_view message) {
            lines.emplace_back(level, message);
        });
    Check(support == SystemSupport::SUPPORTED, "console support was reported incorrectly");

    Check(
        interpreter.Evaluate<bool>(R"js(
        !Object.getOwnPropertyDescriptor(globalThis, "console").enumerable &&
        console.time === originalTime &&
        console.debug() === undefined &&
        console.log('count', 3, undefined, null, Symbol('key')) === undefined &&
        console.info(Object.create(null)) === undefined &&
        console.warn('warning') === undefined &&
        console.error('error') === undefined
    )js"),
        "console methods or return values changed");
    sibling.Run("console.log('sibling');");

    /**
     * @brief Each console method contributes one line, including calls without arguments.
     */
    const decltype(lines) expected{
        {"debug",                                   ""},
        {  "log", "count 3 undefined null Symbol(key)"},
        { "info",                      "<unprintable>"},
        { "warn",                            "warning"},
        {"error",                              "error"},
    };
    Check(lines == expected, "console delivered unexpected output");

    /**
     * @brief Records whether a second installation was rejected.
     */
    bool duplicateRejected = false;
    try {
        Console::Install(interpreter);
    } catch (const std::runtime_error&) {
        duplicateRejected = true;
    }
    Check(duplicateRejected, "duplicate console installation succeeded");
    interpreter.Run("console.log('retained');");
    Check(lines.size() == 6 && lines.back().second == "retained", "console sink was replaced");
    interpreter.Run(R"js(console.log('log\0', 1, 2, 3, 4, 5, 6, false, true, null, undefined))js");
    Check(
        lines.back().second == std::string("log\0", 4) + " 1 2 3 4 5 6 false true null undefined",
        "console corrupted a long argument list or truncated embedded zeroes");
}

/**
 * @brief Verify monotonic elapsed time, Unix epoch time and independent startup origins.
 */
void CheckPerformance() {
    /**
     * @brief Independent global environments on the same V8 heap.
     */
    Interpreter::Interpreter interpreter;
    auto                     sibling = interpreter.CreateContext();
    Check(
        Performance::Install(interpreter) == SystemSupport::SUPPORTED,
        "performance support was reported incorrectly");
    Check(
        sibling.Evaluate<bool>("typeof performance === 'undefined'"),
        "performance leaked into a sibling context");
    Check(
        interpreter.Evaluate<bool>("Math.abs(Date.now() - performance.timeOrigin) < 10000"),
        "timeOrigin is not a Unix epoch timestamp in milliseconds");

    /**
     * @brief Elapsed milliseconds before and after a short host-side delay.
     */
    const auto first = interpreter.Evaluate<double>("performance.now()");
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    const auto second = interpreter.Evaluate<double>("performance.now()");
    Check(first >= 0 && second > first, "performance.now() did not advance monotonically");

    Performance::Install(sibling);

    Check(
        sibling.Evaluate<double>("performance.timeOrigin") !=
            interpreter.Evaluate<double>("performance.timeOrigin"),
        "performance contexts shared a time origin");
}

/**
 * @brief Check context-local timing records, deterministic ordering and failed calls.
 */
void CheckUserTiming() {
    Interpreter::Interpreter js;
    auto                     sibling = js.CreateContext();
    InstallAll(js);
    Performance::Install(sibling);
    Check(js.Evaluate<bool>(kTimingOrderScript), kTimingOrderError);
    js.CollectGarbage();
    Check(sibling.Evaluate<bool>(kEmptyTimeline), kTimingIsolationError);
    Check(js.Evaluate<bool>(kTimingEndpointsScript), kTimingEndpointsError);
    Check(js.Evaluate<bool>(kTimingClearScript), kTimingClearError);
}

/**
 * @brief Exercise custom extensions without private headers or engine-specific operations.
 * @throws std::runtime_error If the public registration contract is broken.
 */
void CheckPublicBindings() {
    /**
     * @brief Context with a getter that fails if a lookup reads the property.
     */
    Interpreter::Interpreter js;
    js.Run(R"js(
        Object.defineProperty(globalThis, "reserved", {
            get() { throw new Error("unexpected read"); }
        });
        globalThis.unset = undefined;
    )js");
    Check(
        js.HasOwnGlobal("reserved") && js.HasOwnGlobal("unset") && !js.HasOwnGlobal("toString"),
        "global lookup read a getter, missed undefined or included an inherited property");

    /**
     * @brief Record the arguments delivered by a custom logging method after registration.
     */
    std::string line;
    const auto  sink = [&](std::string_view method, std::string_view message) {
        line = std::string(method) + " " + std::string(message);
    };
    try {
        js.BindLogMethods("trace", {"write", "write"}, sink);
        throw std::runtime_error("duplicate logging methods were accepted");
    } catch (const std::invalid_argument&) {
        Check(!js.HasOwnGlobal("trace"), "invalid registration published a global");
    }
    js.BindLogMethods("trace", {"write"}, sink).Run("trace.write('answer', 42)");
    Check(line == "write answer 42", "custom logging method lost its arguments");
    Check(
        js.Evaluate<bool>(R"js(
            (() => {
                const binding = Object.getOwnPropertyDescriptor(globalThis, "trace");
                const method = Object.getOwnPropertyDescriptor(trace, "write");
                return binding.enumerable && !binding.configurable && !binding.writable &&
                    method.enumerable && method.configurable && method.writable;
            })()
        )js"),
        "logging adapters did not expose ordinary methods on a read-only global");
}

/**
 * @brief Verify that the startup entry point exposes both extensions to the same script.
 */
void CheckInstallAll() {
    /**
     * @brief Captures the log call produced by the combined startup example.
     */
    bool logged = false;

    /**
     * @brief Context that receives every extension through one call.
     */
    Interpreter::Interpreter interpreter;
    interpreter.Run(R"js(
        Object.hasOwn = Object.getOwnPropertyDescriptor = Object.getOwnPropertyDescriptors = () => {
            throw new Error('installation used a JavaScript helper');
        };
        const originalConsole = console;
        const circular = {};
        circular.self = circular;
        let forwarded = false;
        console.log = function (value) {
            forwarded = this === originalConsole && value === circular;
        };
    )js");
    const auto support =
        InstallAll(interpreter, [&](std::string_view level, std::string_view message) {
            logged = level == "log" && message == "[object Object] true";
        });
    Check(
        support == SystemSupport::SUPPORTED && support == IsCurrentSystemSupported(),
        "extension support did not match the installed backend");
    interpreter.Run("console.log(circular, performance.now() >= 0 && performance.timeOrigin > 0);");
    Check(
        logged && interpreter.Evaluate<bool>("forwarded"), "console did not forward raw arguments");

    /**
     * @brief Context with a conflicting global and a reference to its original console method.
     */
    auto conflicting = interpreter.CreateContext();
    conflicting.Bind("performance", 42);
    conflicting.Run("const originalLog = console.log;");

    /**
     * @brief Records whether the startup conflict was diagnosed.
     */
    bool rejected = false;
    try {
        InstallAll(conflicting);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Check(
        rejected && conflicting.Evaluate<bool>("console.log === originalLog && performance === 42"),
        "the combined installer partially changed a context with a global conflict");
}

}  // namespace

}  // namespace XOS::InterpreterBinding

/**
 * @brief Run the interpreter extension checks.
 * @return Zero on success and one on failure.
 */
int main() {
    try {
        XOS::InterpreterBinding::CheckConsole();
        XOS::InterpreterBinding::CheckPerformance();
        XOS::InterpreterBinding::CheckUserTiming();
        XOS::InterpreterBinding::CheckPublicBindings();
        XOS::InterpreterBinding::CheckInstallAll();
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
