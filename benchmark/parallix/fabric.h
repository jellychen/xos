/**
 * @file fabric.h
 * @brief Replay Warp segmented and indexed device arrays.
 */

#ifndef BENCHMARK_PARALLIX_FABRIC_H
#define BENCHMARK_PARALLIX_FABRIC_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <vector>

namespace XOS::Parallix {

/**
 * @brief Build all Fabric programs for device replay and offline validation.
 * @return One kernel per coordinate type plus row, float and bounds probes.
 * @throws std::logic_error For a failed expansion.
 */
[[nodiscard]] std::vector<Kernel> FabricProbes();

/**
 * @brief Compare direct and redirected updates including unused physical slots.
 * @param computer Selected execution device.
 * @throws std::runtime_error For invalid samples or incorrect words.
 */
void TestFabric(const Computer& computer);

}  // namespace XOS::Parallix

#endif
