/**
 * @file tile-factor.h
 * @brief Exercise cooperative factorization and triangular solves on complete tiles.
 */

#ifndef BENCHMARK_PARALLIX_TILE_FACTOR_H
#define BENCHMARK_PARALLIX_TILE_FACTOR_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <set>
#include <string_view>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Record each tested tile operation using its Warp name.
 * @param names Optional inventory of operations exercised by the probes.
 * @return One graph per reference output.
 * @throws std::logic_error For invalid graph construction.
 */
[[nodiscard]] std::vector<Kernel> TileFactorProbes(std::set<std::string_view>* names = nullptr);

/**
 * @brief Verify two independently factored systems and eight right-hand sides per system.
 * @param computer Selected adapter.
 * @throws std::runtime_error For an invalid reference file or incorrect result.
 */
void TestTileFactor(const Computer& computer);

}  // namespace XOS::Parallix

#endif
