/**
 * @file float64.h
 * @brief Validate device binary64 results and gradients against Warp CPU.
 */

#ifndef BENCHMARK_PARALLIX_FLOAT64_H
#define BENCHMARK_PARALLIX_FLOAT64_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <vector>

namespace XOS::Parallix {

/**
 * @brief Isolate each operation so unrelated exceptional inputs cannot affect a gradient.
 * @return Kernels in reference order.
 * @throws std::logic_error For invalid scalar expressions.
 */
[[nodiscard]] std::vector<Kernel> DoubleProbes();

/**
 * @brief Check both raw words of each result without host floating conversions.
 * @param computer Selected execution device.
 * @throws std::runtime_error For invalid fixtures or mismatches.
 */
void TestDouble(const Computer& computer);

}  // namespace XOS::Parallix

#endif
