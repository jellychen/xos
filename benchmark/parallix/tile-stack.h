/**
 * @file tile-stack.h
 * @brief Verify bounded workgroup stacks with independent host storage.
 */

#ifndef BENCHMARK_PARALLIX_TILE_STACK_H
#define BENCHMARK_PARALLIX_TILE_STACK_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <set>
#include <string_view>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Record the stack operations used by execution and shader checks.
 * @param names Optional inventory of exercised Warp names.
 * @return One probe with two workgroup stacks and one observation buffer.
 * @throws std::logic_error For invalid recorded operations or result counts.
 */
[[nodiscard]] std::vector<Kernel> TileStackProbes(std::set<std::string_view>* names = nullptr);

/**
 * @brief Compare all accepted and rejected slots, values and counts against host vectors.
 * @param computer Selected execution adapter.
 * @throws std::runtime_error For inconsistent stack behavior.
 */
void TestTileStack(const Computer& computer);

}  // namespace XOS::Parallix

#endif
