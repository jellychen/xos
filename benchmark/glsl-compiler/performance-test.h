/**
 * @file performance-test.h
 * @brief Declares the SPIR-V lowering stress test.
 */

#ifndef XOS_BENCHMARK_GLSL_COMPILER_PERFORMANCE_TEST_H
#define XOS_BENCHMARK_GLSL_COMPILER_PERFORMANCE_TEST_H

namespace XOS::Glsl::Test {

/**
 * @brief Checks repeated lowering of a large compute kernel and reports arena usage.
 * @return True on deterministic emission into the same output buffer.
 */
[[nodiscard]] bool MeasureCompute();

}

#endif
