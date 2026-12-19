/**
 * @file interpreter-bench.cc
 * @brief Measures native bindings, retained function calls and array transfer in release builds.
 */

#include <components/interpreter/interpreter.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using XOS::Interpreter::Interpreter;
using XOS::Interpreter::Object;
using XOS::Interpreter::Value;

/**
 * @brief Supplies a simple native method with the same arithmetic as the function benchmark.
 */
class Adder final {
public:

    /**
     * @brief Add two arguments received through the JavaScript binding.
     * @param left First addend.
     * @param right Second addend.
     * @return Sum of the arguments.
     */
    int Add(int left, int right) const noexcept {
        return left + right;
    }
};

/**
 * @brief Verify results and print the median time per operation after warm-up.
 * @param name Workload label.
 * @param operations Timed operations in each sample.
 * @param expected Expected checksum for each run.
 * @param run Workload returning its checksum.
 */
template <class F>
void Measure(const char* name, int operations, std::int64_t expected, F run) {
    using Clock = std::chrono::steady_clock;
    if (run() != expected) {
        throw std::runtime_error(name);
    }

    /**
     * @brief Wall-clock time per operation for each measured run.
     */
    std::array<double, 7> samples;
    for (auto& sample : samples) {
        /**
         * @brief Start time and result checksum of the current measurement.
         */
        const auto start    = Clock::now();
        const auto checksum = run();
        sample =
            std::chrono::duration<double, std::nano>(Clock::now() - start).count() / operations;
        if (checksum != expected) {
            throw std::runtime_error(name);
        }
    }
    std::ranges::sort(samples);
    std::printf("%-25s %7.2f ns/op\n", name, samples[samples.size() / 2]);
}

}  // namespace

/**
 * @brief Run the interpreter performance workloads without the optional debugger.
 * @return Zero if all measured workloads produce their expected result.
 */
int main() {
    /**
     * @brief Shared isolate used by the workloads, with the optional debugger disabled.
     */
    Interpreter interpreter;

    /**
     * @brief Include parsing and evaluation with a different observable result on every call.
     */
    interpreter.Run("globalThis.tick = 0;");
    Measure("Repeated Evaluate", 10000, 50005000, [&] {
        interpreter.Set("tick", 0);
        int sum = 0;
        for (int i = 0; i < 10000; ++i) {
            sum += interpreter.Evaluate<int>(
                "globalThis.tick = (globalThis.tick + 1) | 0;", "tick.js");
        }
        return sum;
    });

    /**
     * @brief Exercise engine builtins without any native calls inside the measured loops.
     */
    const auto repeat = interpreter.EvaluateObject(R"JS(
        () => {
            let sum = 0;
            for (let i = 0; i < 2000; ++i) {
                const text = 'abc'.repeat(4096);
                sum += text.charCodeAt(i % 3);
            }
            return sum;
        }
    )JS");
    Measure("String.repeat 12 KiB", 2000, 195999, [&] { return repeat.Call<int>(); });
    const auto fill = interpreter.EvaluateObject(R"JS(
        () => {
            let sum = 0;
            for (let i = 0; i < 2000; ++i) {
                const values = new Array(4096).fill(i);
                sum += values[i] + values[4095];
            }
            return sum;
        }
    )JS");
    Measure("Array.fill 4096", 2000, 3998000, [&] { return fill.Call<int>(); });
    interpreter
        .Bind(
            "addNative",
            [](int left, int right) {
                return left + right;
    })
        .BindClass<Adder>("Adder", {{"add", &Adder::Add}})
        .Bind("makeAdder", [] { return Adder{}; })
        .Bind(
            "makeArray", [values = Value::TakeArray(std::vector<Value>(128, 2))]() -> const Value& {
                return values;
            });

    /**
     * @brief Identical native instance returned either as shared ownership or a retained wrapper.
     */
    const auto sharedAdder = std::make_shared<Adder>();
    interpreter.Bind(
        "getSharedAdder", [sharedAdder]() -> const std::shared_ptr<Adder>& { return sharedAdder; });
    interpreter.Bind(
        "getWrappedAdder",
        [wrapped = interpreter.Wrap(sharedAdder)]() -> const Object& { return wrapped; });

    /**
     * @brief Retained, compiled workloads keep script setup outside the measurements.
     */
    const auto scripts = interpreter.EvaluateObject(R"JS(
        (() => {
            const adder = new Adder();
            return {
                nativeFunction() {
                    let sum = 0;
                    for (let i = 0; i < 1_000_000; ++i) sum += addNative(i & 255, 2);
                    return sum;
                },
                nativeMethod() {
                    let sum = 0;
                    for (let i = 0; i < 1_000_000; ++i) sum += adder.add(i & 255, 2);
                    return sum;
                },
                returnedInstance() {
                    let sum = 0;
                    for (let i = 0; i < 20_000; ++i) sum += makeAdder().add(i & 255, 2);
                    return sum;
                },
                constructedInstance() {
                    let sum = 0;
                    for (let i = 0; i < 20_000; ++i) sum += new Adder().add(i & 255, 2);
                    return sum;
                },
                sharedInstance() {
                    let sum = 0;
                    for (let i = 0; i < 20_000; ++i) sum += getSharedAdder().add(i & 255, 2);
                    return sum;
                },
                wrappedInstance() {
                    let sum = 0;
                    for (let i = 0; i < 20_000; ++i) sum += getWrappedAdder().add(i & 255, 2);
                    return sum;
                },
                addScript: (left, right) => left + right,
                makeObject: () => ({}),
                bufferSize: object => object.payload.byteLength,
                arrayTransfer() {
                    let sum = 0;
                    for (let i = 0; i < 20_000; ++i) sum += makeArray()[i & 127];
                    return sum;
                },
            };
        })()
    )JS");

    /**
     * @brief Compiled loop dispatching two numeric arguments to a free native callback.
     */
    const auto nativeFunction = scripts.GetObject("nativeFunction");
    Measure("JS -> C++ function", 1'000'000, 129'493'856, [&] {
        return nativeFunction.Call<std::int64_t>();
    });

    /**
     * @brief Compiled loop dispatching the same arguments to a native instance method.
     */
    const auto nativeMethod = scripts.GetObject("nativeMethod");
    Measure("JS -> C++ class method", 1'000'000, 129'493'856, [&] {
        return nativeMethod.Call<std::int64_t>();
    });

    /**
     * @brief Equivalent workloads creating a short-lived native instance and calling a method.
     */
    const auto returned    = scripts.GetObject("returnedInstance");
    const auto constructed = scripts.GetObject("constructedInstance");
    Measure("Return native + method", 20'000, 2'586'416, [&] { return returned.Call<int>(); });
    Measure("new native + method", 20'000, 2'586'416, [&] { return constructed.Call<int>(); });

    /**
     * @brief Compare identity lookup and direct handle return for one shared instance.
     */
    const auto shared  = scripts.GetObject("sharedInstance");
    const auto wrapped = scripts.GetObject("wrappedInstance");
    Measure("Return shared + method", 20'000, 2'586'416, [&] { return shared.Call<int>(); });
    Measure("Return wrapped + method", 20'000, 2'586'416, [&] { return wrapped.Call<int>(); });

    /**
     * @brief JavaScript function retained across individual C++ calls.
     */
    const auto addScript = scripts.GetObject("addScript");
    Measure("C++ -> JS function", 100'000, 5'000'150'000, [&] {
        /**
         * @brief Checksum of all native-to-script calls in the sample.
         */
        std::int64_t sum = 0;
        for (int index = 0; index < 100'000; ++index) {
            sum += addScript.Call<int>(index, 2);
        }
        return sum;
    });

    /**
     * @brief Compiled loop consuming an element from each transferred array.
     */
    const auto arrayTransfer = scripts.GetObject("arrayTransfer");
    Measure("C++ -> JS 128-item array", 20'000, 40'000, [&] { return arrayTransfer.Call<int>(); });

    /**
     * @brief Compiled helpers and a reusable native payload for binary transfers.
     */
    const auto                   makeObject = scripts.Get<Object>("makeObject");
    const auto                   bufferSize = scripts.Get<Object>("bufferSize");
    const std::vector<std::byte> bytes(1'048'576, std::byte{0x5a});

    /**
     * @brief Number of one-megabyte buffers bound per sample.
     */
    constexpr int kTransfers = 16;
    const auto    transfer   = [&](auto&& publish) {
        /**
         * @brief Total bytes observed in JavaScript for this sample.
         */
        std::int64_t transferred = 0;
        for (int index = 0; index < kTransfers; ++index) {
            auto object = makeObject.Call<Object>();
            publish(object);
            transferred += bufferSize.Call<int>(object);
        }
        return transferred;
    };
    Measure("Bind 1 MiB via Value", kTransfers, kTransfers * bytes.size(), [&] {
        return transfer([&](Object& object) { object.Bind("payload", Value::Buffer(bytes)); });
    });
    Measure("Bind 1 MiB directly", kTransfers, kTransfers * bytes.size(), [&] {
        return transfer([&](Object& object) { object.Bind("payload", bytes); });
    });

    /**
     * @brief Fractional inputs and alternating flags exercise strict scalar conversions.
     */
    interpreter.Bind("offset", [](double value, double delta, bool positive) {
        return positive ? value + delta : value - delta;
    });
    const auto offset = interpreter.EvaluateObject(R"JS(
        () => {
            let sum = 0;
            for (let i = 0; i < 1_000_000; ++i) {
                sum += offset((i & 255) + 0.5, 0.25, (i & 1) === 0);
            }
            return sum;
        }
    )JS");
    Measure("JS -> C++ double/bool", 1'000'000, 127'993'856, [&] {
        return offset.Call<std::int64_t>();
    });

    /**
     * @brief Read the size and last element of each argument to verify payload transfer.
     */
    const auto binary =
        interpreter.EvaluateObject("b => b.byteLength + new Uint8Array(b)[b.byteLength - 1]");
    const auto text = interpreter.EvaluateObject("s => s.length + s.charCodeAt(s.length - 1)");
    const std::string message(65'536, 'x');
    Measure("Call 1 MiB buffer", kTransfers, kTransfers * (bytes.size() + 0x5a), [&] {
        /**
         * @brief Accumulated results from independent JavaScript ArrayBuffers.
         */
        int sum = 0;
        for (int i = 0; i < kTransfers; ++i) {
            sum += binary.Call<int>(bytes);
        }
        return sum;
    });
    /*
     * Reuse a single backing store across calls. Touch the last byte on both sides so
     * the checksum would fail if JavaScript read an independent snapshot.
     */
    if (Interpreter::SupportsSharedBuffer()) {
        /**
         * @brief One host allocation and its persistent JavaScript handle.
         */
        const auto    memory = std::make_shared<std::byte[]>(bytes.size());
        const auto    buffer = interpreter.ShareBuffer(memory, bytes.size());
        constexpr int kCalls = 32'768;
        Measure("Call 1 MiB shared", kCalls, kCalls * (bytes.size() + 127) + kCalls / 2, [&] {
            /**
             * @brief Total of the lengths and changing byte values read by JavaScript.
             */
            std::int64_t sum = 0;
            for (int i = 0; i < kCalls; ++i) {
                memory[bytes.size() - 1] = static_cast<std::byte>(i & 255);
                sum += binary.Call<int>(buffer);
            }
            return sum;
        });
    }
    /*
     * Read the same JS-created buffer via an owned snapshot and a pinned view.
     * Both measurements verify the original size and last byte.
     */
    if (Interpreter::SupportsBufferAccess()) {
        /**
         * @brief Persistent JS allocation reused for all native reads.
         */
        const auto source = interpreter.EvaluateObject(
            "(() => { const b = new Uint8Array(1048576); b[1048575] = 90; return b.buffer; })()");
        constexpr int kReads = 32768;
        Measure("Read 1 MiB snapshot", kTransfers, kTransfers * (bytes.size() + 90), [&] {
            /**
             * @brief Checksum across owned data snapshots.
             */
            std::int64_t sum = 0;
            for (int i = 0; i < kTransfers; ++i) {
                /**
                 * @brief Hold the copied value for the entire borrow.
                 */
                const auto value = source.GetValue();
                const auto data  = *value.GetBuffer();
                sum += data.size() + data.back();
            }
            return sum;
        });
        Measure("Read 1 MiB pinned", kReads, kReads * (bytes.size() + 90), [&] {
            /**
             * @brief Checksum across pins of the same live JS storage.
             */
            std::int64_t sum = 0;
            for (int i = 0; i < kReads; ++i) {
                /**
                 * @brief Shared owner valid through the last byte read.
                 */
                const auto buffer = source.GetBuffer();
                sum += buffer.Size() + buffer.Bytes().back();
            }
            return sum;
        });
    }
    Measure("Call 64 KiB text", 256, 256 * (message.size() + 'x'), [&] {
        /**
         * @brief Accumulated results from strings passed by the caller.
         */
        int sum = 0;
        for (int i = 0; i < 256; ++i) {
            sum += text.Call<int>(message);
        }
        return sum;
    });

    /**
     * @brief Startup cost includes the first script and disposal of each temporary interpreter.
     */
    constexpr int kStarts        = 64;
    const auto    measureStartup = [&](const char* label, auto&& create) {
        Measure(label, kStarts, 42 * kStarts, [&] {
            int sum = 0;
            for (int i = 0; i < kStarts; ++i) {
                auto instance = create();
                sum += instance.template Evaluate<int>("40 + 2");
            }
            return sum;
        });
    };
    measureStartup("New isolate + script", [] { return Interpreter(); });
    measureStartup("Shared context + script", [&] { return interpreter.CreateContext(); });
}
