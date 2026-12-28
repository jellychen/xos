/**
 * @file particle.h
 * @brief Exercise changing array sizes and multi-output particle expressions.
 */

#ifndef BENCHMARK_PARALLIX_PARTICLE_H
#define BENCHMARK_PARALLIX_PARTICLE_H

#include <parallix/core/computer.h>

#include <cstddef>
#include <cstdint>
#include <iosfwd>

namespace XOS::Parallix {

/**
 * @brief Compare repeated multi-input maps with a Warp particle trajectory and its gradients.
 * @param computer Bound general-purpose device.
 * @param input Binary particle payload following the common stress header.
 * @param seed Original input seed for reproducible diagnostics.
 * @param lanes Total rows across all batches.
 * @param batches Number of launches, including empty domains.
 * @return Total number of raw result words that differ from Warp CPU.
 * @throws std::runtime_error For malformed fixtures or incorrect result extents.
 */
[[nodiscard]] std::size_t TestParticleStress(
    const Computer& computer,
    std::istream&   input,
    std::uint32_t   seed,
    std::uint32_t   lanes,
    std::uint32_t   batches);

}  // namespace XOS::Parallix

#endif
