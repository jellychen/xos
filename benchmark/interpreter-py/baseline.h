/**
 * @file baseline.h
 * @brief Defines the shared workload and the handwritten CPython comparison entry points.
 */

#ifndef BENCHMARK_INTERPRETER_PY_BASELINE_H
#define BENCHMARK_INTERPRETER_PY_BASELINE_H

#include <cstdint>

namespace XOS::Python::Benchmark {

/**
 * @brief Calls per timed sample in each direction.
 */
inline constexpr int kIterations = 500000;

/**
 * @brief Shared native arithmetic with an exact result for any two 32-bit inputs.
 * @param a First operand.
 * @param b Second operand.
 * @return Widened integer sum.
 */
inline std::int64_t Add(int a, int b) noexcept {
    return static_cast<std::int64_t>(a) + b;
}

/**
 * @brief Install the handwritten native callback in the benchmark's main module.
 * @pre The calling thread holds the Python lock.
 * @throws std::runtime_error If installation fails.
 */
void InstallBaseline();

/**
 * @brief Execute the cached Python function through handwritten C API calls.
 * @param batch True to acquire the Python lock once per sample instead of once per call.
 * @return Sum of the converted Python results for validation.
 * @throws std::runtime_error On a failed lookup, invocation or conversion.
 */
[[nodiscard]] std::int64_t RunBaseline(bool batch);

}

#endif
