/**
 * @file interpreter-bench.cc
 * @brief Compares bidirectional typed calls with equivalent handwritten CPython operations.
 */

#include "baseline.h"

#include <components/interpreter-py/interpreter.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>

namespace XOS::Python::Benchmark {
namespace {

/**
 * @brief Costs per invocation measured over the same single-threaded loop.
 */
struct Sample final {
    /**
     * @brief Monotonic elapsed nanoseconds, including scheduler delays.
     */
    double elapsed_ns_;

    /**
     * @brief Process clock nanoseconds, zero when the clock is unavailable.
     */
    double cpu_ns_;
};

/**
 * @brief Calculate the expected sum independently of both VM implementations.
 * @return Checksum for the fixed sequence of integer operands.
 */
std::int64_t Expected() noexcept {
    std::int64_t sum = 0;
    for (int index = 0; index < kIterations; ++index) {
        sum += Add(index & 127, 2);
    }
    return sum;
}

/**
 * @brief Time one complete sample and verify all returned values through their sum.
 * @param operation One loop of kIterations calls.
 * @return Elapsed and process clock nanoseconds per call.
 * @throws std::runtime_error If the checksum differs.
 */
template <class F>
Sample Measure(const F& operation) {
    /*
     * Both timers cover the full loop. Checksum validation runs outside both intervals.
     */
    using Clock         = std::chrono::steady_clock;
    const auto start    = Clock::now();
    const auto cpuStart = std::clock();
    const auto sum      = operation();
    const auto cpuEnd   = std::clock();
    const auto elapsed  = Clock::now() - start;
    if (sum != Expected()) {
        throw std::runtime_error("benchmark checksum mismatch");
    }
    const double cpu =
        cpuStart != std::clock_t(-1) && cpuEnd != std::clock_t(-1) && cpuEnd > cpuStart
            ? (static_cast<double>(cpuEnd) - cpuStart) * 1e9 / CLOCKS_PER_SEC
            : 0.0;
    return {
        std::chrono::duration<double, std::nano>(elapsed).count() / kIterations, cpu / kIterations};
}

/**
 * @brief Warm both paths and alternate their order to limit drift between samples.
 * @param label Workload description.
 * @param raw Handwritten control.
 * @param bound Public API equivalent.
 * @throws std::exception If a workload fails.
 */
template <class F, class G>
void Compare(const char* label, const F& raw, const G& bound) {
    Measure(raw);
    Measure(bound);

    /*
     * Use the middle sample to reduce sensitivity to preemption.
     */
    std::array<Sample, 11> direct{};
    std::array<Sample, 11> wrapped{};
    for (std::size_t index = 0; index < direct.size(); ++index) {
        if (index % 2 == 0) {
            direct[index]  = Measure(raw);
            wrapped[index] = Measure(bound);
        } else {
            wrapped[index] = Measure(bound);
            direct[index]  = Measure(raw);
        }
    }

    /*
     * The middle sample may differ for each clock. Omit unavailable clock readings
     * to avoid division by zero on hosts with a low-resolution process timer.
     */
    auto report = [&](const char* timer, double Sample::* field) {
        std::ranges::sort(direct, {}, field);
        std::ranges::sort(wrapped, {}, field);
        const auto mid      = direct.size() / 2;
        const auto baseline = direct[mid].*field;
        const auto binding  = wrapped[mid].*field;
        if (baseline > 0 && binding > 0) {
            std::cout << std::left << std::setw(28) << label << std::setw(8) << timer << " raw "
                      << baseline << " ns   bound " << binding << " ns   ratio "
                      << binding / baseline << '\n';
        }
    };
    report("elapsed", &Sample::elapsed_ns_);
    report("clock", &Sample::cpu_ns_);
}

}

/**
 * @brief Benchmark a direct native entry point and cached calls with both lock policies.
 * @throws std::exception On setup or validation failure.
 */
void Run() {
    Interpreter py;
    py.Bind<&Add>("bound_add");
    py.Run(R"PY(
def python_add(a, b):
    return a + b
def loop(fn, count):
    total = 0
    for i in range(count):
        total += fn(i & 127, 2)
    return total
)PY");

    /*
     * Both paths use the very same Python code object and integer inputs.
     */
    const auto target = py.Get("python_add");
    const auto module = py.Import("__main__");
    module.Set("python_add", target);
    {
        const Lock lock;
        InstallBaseline();
    }
    const auto raw   = module.Get("raw_add");
    const auto bound = py.Get("bound_add");
    const auto loop  = py.GetFunction<std::int64_t>("loop");
    std::cout << std::fixed << std::setprecision(3) << py.Import("sys").Get<std::string>("version")
              << '\n';
    Compare(
        "Python -> C++",
        [&] { return loop(raw, kIterations); },
        [&] { return loop(bound, kIterations); });
    Compare(
        "C++ -> Python, one lock",
        [] { return RunBaseline(true); },
        [&] {
            const Lock   lock;
            std::int64_t sum = 0;
            for (int index = 0; index < kIterations; ++index) {
                sum += target.CallLocked<int>(lock, index & 127, 2);
            }
            return sum;
        });
    Compare(
        "C++ -> Python, per call",
        [] { return RunBaseline(false); },
        [&] {
            std::int64_t sum = 0;
            for (int index = 0; index < kIterations; ++index) {
                sum += target.Call<int>(index & 127, 2);
            }
            return sum;
        });
}

}

/**
 * @brief Run the controlled comparison and print median costs.
 * @return Zero if both implementations produced the expected values.
 */
int main() {
    try {
        XOS::Python::Benchmark::Run();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
