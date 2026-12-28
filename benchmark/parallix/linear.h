/**
 * @file linear.h
 * @brief Exercise shaped values and their derivatives on a selected device.
 */

#ifndef BENCHMARK_PARALLIX_LINEAR_H
#define BENCHMARK_PARALLIX_LINEAR_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <iosfwd>

namespace XOS::Parallix {

/**
 * @brief Record the vector, matrix and composition probes for device code validation.
 * @param lanes Number of lanes per shape, at most 65536.
 * @return The same kernels dispatched by the numerical tests, in reference order.
 * @throws std::logic_error For a rejected graph.
 */
[[nodiscard]] std::vector<Kernel> LinearProbes(unsigned lanes = 9);

/**
 * @brief Compare the selected device with independent Warp CPU forward and Tape samples.
 * @param computer Device on which to run all probes.
 * @throws std::runtime_error For invalid references, mismatches or accepted invalid inputs.
 */
void TestLinear(const Computer& computer);

/**
 * @brief Compare every stress lane against Warp CPU without a numerical tolerance.
 * @param computer Selected general-purpose device.
 * @param input Little-endian fixture rewound for this adapter.
 * @param reference Verified CPU trace for random program replay.
 * @return Number of differing raw result words, including signed zeros.
 * @throws std::runtime_error For missing, malformed or truncated input.
 */
[[nodiscard]] std::size_t TestWarpStress(
    const Computer&             computer,
    std::istream&               input,
    std::vector<std::uint32_t>& reference);

}  // namespace XOS::Parallix

#endif
