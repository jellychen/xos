/**
 * @file grid.h
 * @brief Expose the grid test graph for execution and binary validation.
 */

#ifndef BENCHMARK_PARALLIX_GRID_H
#define BENCHMARK_PARALLIX_GRID_H

#include <parallix/core/computer.h>
#include <parallix/core/ir/kernel.h>

namespace XOS::Parallix {

/**
 * @brief Record a grid probe with candidate and exact neighborhood sums.
 * @return Reusable graph.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Kernel GridProbe();

/**
 * @brief Compare grouped and rebuilt grids to Warp and direct all-pairs searches.
 * @param computer Execution device for all probes.
 * @throws std::runtime_error For mismatched outputs or missing fixtures.
 */
void TestGrid(const Computer& computer);

}  // namespace XOS::Parallix

#endif
