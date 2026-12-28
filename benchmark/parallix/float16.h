/**
 * @file float16.h
 * @brief Verify typed binary16, bfloat16 and binary32 kernels against Warp CPU.
 */

#ifndef BENCHMARK_PARALLIX_FLOAT16_H
#define BENCHMARK_PARALLIX_FLOAT16_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <cstdint>
#include <iosfwd>
#include <vector>
#include <string_view>

namespace XOS::Parallix {

/**
 * @brief Verify each packed observation from one scalar or shaped group.
 * @param computer Selected adapter.
 * @param input Stream positioned at the first input of this group.
 * @param graph Program matching the layout.
 * @param label Stable identifier for the bit manifest.
 * @param inputs Input words per row.
 * @param columns Expected output words per row.
 * @throws std::runtime_error For incomplete or mismatched data.
 */
void ComparePacked(
    const Computer&  computer,
    std::istream&    input,
    const Kernel&    graph,
    std::string_view label,
    unsigned         inputs,
    unsigned         columns);

/**
 * @brief Build typed scalar probes in reference file order.
 * @return One graph per floating format.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] std::vector<Kernel> FloatScalarProbes();

/**
 * @brief Check every packed result against the pinned Warp kernels.
 * @param computer Selected device.
 * @throws std::runtime_error For a malformed fixture or differing result.
 */
void TestFloatScalars(const Computer& computer);

/**
 * @brief Check conversions, remainders and random chains first on CPU, then on every adapter.
 * @param computer Selected adapter.
 * @param input Binary Warp trace after its header.
 * @param seed Program seed.
 * @param lanes Program count per format.
 * @param steps Number of arithmetic operations per chain.
 * @param reference CPU observations shared with subsequent device runs.
 * @return Number of unequal words.
 * @throws std::runtime_error For an invalid trace, changed reference or dispatch failure.
 */
[[nodiscard]] std::size_t TestFloat16Stress(
    const Computer&             computer,
    std::istream&               input,
    std::uint32_t               seed,
    std::uint32_t               lanes,
    std::uint32_t               steps,
    std::vector<std::uint32_t>& reference);

/**
 * @brief Build the binary16 and binary32 vector kernels in fixture order.
 * @return One kernel per precision and length.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] std::vector<Kernel> FloatVectorProbes();

/**
 * @brief Check every component of the vector, scalar and matrix outputs.
 * @param computer Selected device.
 * @throws std::runtime_error For a malformed fixture or differing result.
 */
void TestFloatVectors(const Computer& computer);

}  // namespace XOS::Parallix

#endif
