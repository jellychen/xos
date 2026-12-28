/**
 * @file tile-view.h
 * @brief Validate shared tile aliases, transforms and reductions.
 */

#ifndef BENCHMARK_PARALLIX_TILE_VIEW_H
#define BENCHMARK_PARALLIX_TILE_VIEW_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <set>

namespace XOS::Parallix {

/**
 * @brief Record shared views, casts, maps and both reduction forms.
 * @param names Optional inventory of exercised Warp names.
 * @return Kernels in fixture order followed by an overlap test.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] std::vector<Kernel> TileViewProbes(std::set<std::string_view>* names = nullptr);

/**
 * @brief Compare view writes and reductions with Warp CPU and snapshot semantics.
 * @param computer Selected backend.
 * @throws std::runtime_error For invalid references or inconsistent device results.
 */
void TestTileView(const Computer& computer);

}  // namespace XOS::Parallix

#endif
