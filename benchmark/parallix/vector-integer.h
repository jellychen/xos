/**
 * @file vector-integer.h
 * @brief Check integer vector operations against Warp CPU.
 */

#ifndef BENCHMARK_PARALLIX_VECTOR_INTEGER_H
#define BENCHMARK_PARALLIX_VECTOR_INTEGER_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <vector>

namespace XOS::Parallix {

/**
 * @brief Generate one kernel per scalar type and vector length.
 * @return Programs in the order of the pinned Warp fixture.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] std::vector<Kernel> IntegerVectorProbes();

/**
 * @brief Check all result columns against concrete Warp CPU vector overloads.
 * @param computer Device chosen by the caller.
 * @throws std::runtime_error For malformed input or any differing word.
 */
void TestIntegerVectors(const Computer& computer);

}  // namespace XOS::Parallix

#endif
