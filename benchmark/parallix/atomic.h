/**
 * @file atomic.h
 * @brief Replay scalar atomics with independent Warp CPU observations.
 */

#ifndef BENCHMARK_PARALLIX_ATOMIC_H
#define BENCHMARK_PARALLIX_ATOMIC_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <cstdint>
#include <iosfwd>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Build the complete structural test set for offline and device runs.
 * @return One graph per layout plus boundary and contention probes.
 * @throws std::logic_error For a failed expansion.
 */
[[nodiscard]] std::vector<Kernel> AtomicProbes();

/**
 * @brief Validate both graph frontends with and without the common optimizer.
 * @param computer Selected compute adapter.
 * @throws std::runtime_error For malformed reference data or a changed word.
 */
void TestAtomicIR(const Computer& computer);

/**
 * @brief Compare snapshots and physical words with independent Warp launches.
 * @param computer Selected adapter.
 * @throws std::runtime_error For malformed data, wrong results or lost updates.
 */
void TestAtomic(const Computer& computer);

/**
 * @brief Verify every random atomic operation on CPU before checking any other adapter.
 * @param computer Selected adapter.
 * @param input Binary stream positioned at the first observation.
 * @param seed Stream seed.
 * @param lanes Total number of independent programs.
 * @param steps Number of updates per program.
 * @param reference CPU results retained across all devices.
 * @return Number of mismatched words.
 * @throws std::runtime_error For invalid inputs, a changed reference or a dispatch failure.
 */
[[nodiscard]] std::size_t TestAtomicStress(
    const Computer&             computer,
    std::istream&               input,
    std::uint32_t               seed,
    std::uint32_t               lanes,
    std::uint32_t               steps,
    std::vector<std::uint32_t>& reference);

}  // namespace XOS::Parallix

#endif
