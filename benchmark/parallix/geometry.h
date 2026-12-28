/**
 * @file geometry.h
 * @brief Check spatial cursors, triangle contacts and signed mesh queries.
 */

#ifndef BENCHMARK_PARALLIX_GEOMETRY_H
#define BENCHMARK_PARALLIX_GEOMETRY_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <set>

namespace XOS::Parallix {

/**
 * @brief Record the same geometry programs for execution and code validation.
 * @param names Optional set receiving all Warp names used during recording.
 * @return Programs in reference column order.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] std::vector<Kernel> GeometryProbes(std::set<std::string_view>* names = nullptr);

/**
 * @brief Check spatial queries against Warp and grouped refits against original IDs.
 * @param computer Selected adapter.
 * @throws std::runtime_error For any missing or unequal observation.
 */
void TestGeometryQueries(const Computer& computer);

}  // namespace XOS::Parallix

#endif
