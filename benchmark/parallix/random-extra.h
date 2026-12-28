/**
 * @file random-extra.h
 * @brief Verify per-lane random streams and procedural fields on each device.
 */

#ifndef BENCHMARK_PARALLIX_RANDOM_EXTRA_H
#define BENCHMARK_PARALLIX_RANDOM_EXTRA_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <set>
#include <string_view>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Record the programs used for both execution and shader validation.
 * @param names Optional inventory of all Warp names exercised by the probes.
 * @return Signed and tiled streams, event draws and two field programs.
 * @throws std::logic_error For invalid graph operations or component counts.
 */
[[nodiscard]] std::vector<Kernel> RandomExtraProbes(std::set<std::string_view>* names = nullptr);

/**
 * @brief Compare sampled streams, event counts and lattice fields with Warp.
 * @param computer Selected adapter.
 * @throws std::runtime_error For invalid fixture data or an unexpected result.
 */
void TestRandomExtra(const Computer& computer);

}  // namespace XOS::Parallix

#endif
