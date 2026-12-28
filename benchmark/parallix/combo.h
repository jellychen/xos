/**
 * @file combo.h
 * @brief Compare distinct random programs against Warp CPU and the verified portable CPU.
 */

#ifndef BENCHMARK_PARALLIX_COMBO_H
#define BENCHMARK_PARALLIX_COMBO_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <cstdint>
#include <iosfwd>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Build a device-resident program mixing previous outputs with the complete smoke trace.
 * @param seed Seed for the independent Warp-compatible stream per lane.
 * @return Device graph exposing all 64 intermediate words.
 * @throws std::logic_error For an invalid recording.
 */
[[nodiscard]] Kernel FeedbackProbe(std::uint32_t seed);

/**
 * @brief Build one data-driven kernel for all of the random programs.
 * @return Device graph with an intermediate raw result at every step.
 * @throws std::logic_error For a rejected recording.
 */
[[nodiscard]] Kernel ComboProbe();

/**
 * @brief Compare each program with Warp on CPU and then against the verified CPU trace.
 * @param computer Selected device.
 * @param input Payload following the stress header.
 * @param seed Seed reported on replay.
 * @param lanes Number of distinct programs.
 * @param steps Number of trace words per program.
 * @param reference CPU results retained by the caller for later adapters.
 * @return Count of unequal intermediate words.
 * @throws std::runtime_error For malformed input, missing reference or duplicate programs.
 */
[[nodiscard]] std::size_t TestComboStress(
    const Computer&             computer,
    std::istream&               input,
    std::uint32_t               seed,
    std::uint32_t               lanes,
    std::uint32_t               steps,
    std::vector<std::uint32_t>& reference);

}  // namespace XOS::Parallix

#endif
