/**
 * @file decompose.h
 * @brief Validate small matrices and workgroup factorizations.
 */

#ifndef BENCHMARK_PARALLIX_DECOMPOSE_H
#define BENCHMARK_PARALLIX_DECOMPOSE_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <set>

namespace XOS::Parallix {

/**
 * @brief Record the tested decomposition operations.
 * @param names Optional inventory of exercised Warp names.
 * @return Four scalar kernels and three distributed tile kernels.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] std::vector<Kernel> DecompositionProbes(std::set<std::string_view>* names = nullptr);

/**
 * @brief Compare all factors with Warp CPU and reconstruct each input.
 * @param computer Selected backend.
 * @throws std::runtime_error For invalid references or inconsistent device results.
 */
void TestDecomposition(const Computer& computer);

}  // namespace XOS::Parallix

#endif
