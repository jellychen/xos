/**
 * @file arrays.h
 * @brief Validate private arrays, casts and storage bounds.
 */

#ifndef BENCHMARK_PARALLIX_ARRAYS_H
#define BENCHMARK_PARALLIX_ARRAYS_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <set>

namespace XOS::Parallix {

/**
 * @brief Record private and external array accesses.
 * @param names Optional inventory of exercised Warp names.
 * @return One graph per array test.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] std::vector<Kernel> ArrayProbes(std::set<std::string_view>* names = nullptr);

/**
 * @brief Compare private arrays with Warp CPU and test lane isolation.
 * @param computer Selected backend.
 * @throws std::runtime_error For invalid references or inconsistent device results.
 */
void TestArray(const Computer& computer);

}  // namespace XOS::Parallix

#endif
