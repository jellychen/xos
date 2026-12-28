/**
 * @file volume.h
 * @brief Verify volume sampling and coordinate transforms against Warp.
 */

#ifndef BENCHMARK_PARALLIX_VOLUME_H
#define BENCHMARK_PARALLIX_VOLUME_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <set>
#include <string_view>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Record the programs used for both execution and shader validation.
 * @param names Optional inventory of all Warp names exercised by the probes.
 * @return Programs ordered by columns of the Warp reference.
 * @throws std::logic_error For invalid graph operations or component counts.
 */
[[nodiscard]] std::vector<Kernel> VolumeProbes(std::set<std::string_view>* names = nullptr);

/**
 * @brief Compare samples, gradients, indices and coordinate maps with a complete Warp leaf.
 * @param computer Selected adapter.
 * @throws std::runtime_error For invalid fixture data or an unexpected result.
 */
void TestVolumes(const Computer& computer);

}  // namespace XOS::Parallix

#endif
