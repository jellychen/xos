/**
 * @file tile-write.h
 * @brief Validate indexed tile access and atomic updates.
 */

#ifndef BENCHMARK_PARALLIX_TILE_WRITE_H
#define BENCHMARK_PARALLIX_TILE_WRITE_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <set>

namespace XOS::Parallix {

/**
 * @brief Record indexed group transfers and global atomics.
 * @param names Optional inventory of exercised Warp names.
 * @return Scatter, disjoint writes and contended writes.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] std::vector<Kernel> TileWriteProbes(std::set<std::string_view>* names = nullptr);

/**
 * @brief Compare distributed transfers and all old values with references.
 * @param computer Selected backend.
 * @throws std::runtime_error For invalid references or inconsistent device results.
 */
void TestTileWrite(const Computer& computer);

}  // namespace XOS::Parallix

#endif
