/**
 * @file tiled-queries.h
 * @brief Exercise cooperative spatial cursors and indexed mesh attributes.
 */

#ifndef BENCHMARK_PARALLIX_TILED_QUERIES_H
#define BENCHMARK_PARALLIX_TILED_QUERIES_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <set>
#include <string_view>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Record the cooperative queries and mesh accessor tested on each adapter.
 * @param names Optional inventory of Warp spellings used by these kernels.
 * @return Six traversal kernels followed by the mesh view kernel.
 * @throws std::logic_error For malformed graph operations.
 */
[[nodiscard]] std::vector<Kernel> TiledQueryProbes(std::set<std::string_view>* names = nullptr);

/**
 * @brief Check primitive multiplicities, traversal completion and vertex attributes.
 * @param computer Selected adapter.
 * @throws std::runtime_error For mismatched results.
 */
void TestTiledQueries(const Computer& computer);

}  // namespace XOS::Parallix

#endif
