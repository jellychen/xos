/**
 * @file tiles.h
 * @brief Verify cooperative tile kernels and their device lowering.
 */

#ifndef BENCHMARK_PARALLIX_TILES_H
#define BENCHMARK_PARALLIX_TILES_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <set>

namespace XOS::Parallix {

/**
 * @brief Record the graphs used for both device execution and binary validation.
 * @param names Optional set receiving every Warp name invoked while recording.
 * @return Kernels in reference column order.
 * @throws std::logic_error For invalid graphs.
 */
[[nodiscard]] std::vector<Kernel> TileProbes(std::set<std::string_view>* names = nullptr);

/**
 * @brief Record a strided input test with live registers and nested local writes.
 * @return Graph requiring two complete workgroups.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Kernel TileEdges();

/**
 * @brief Record a reduction with atomic and scalar side effects at the tail.
 * @return One graph shared between aligned and partially occupied launches.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Kernel TileTail();

/**
 * @brief Run workgroup primitives and compare against Warp and host expectations.
 * @param computer Selected adapter.
 * @throws std::runtime_error For any missing or unequal observation.
 */
void TestTiles(const Computer& computer);

}  // namespace XOS::Parallix

#endif
