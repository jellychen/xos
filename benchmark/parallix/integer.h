/**
 * @file integer.h
 * @brief Replay signed and unsigned expressions against Warp CPU.
 */

#ifndef BENCHMARK_PARALLIX_INTEGER_H
#define BENCHMARK_PARALLIX_INTEGER_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <cstdint>
#include <iosfwd>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Build all fixed integer programs for code generation and execution.
 * @return One kernel per Warp integer type in fixture order.
 * @throws std::logic_error For a failed graph expansion.
 */
[[nodiscard]] std::vector<Kernel> IntegerProbes();

/**
 * @brief Compare fixed integer columns, including high words, with Warp CPU.
 * @param computer Selected adapter.
 * @throws std::runtime_error For invalid fixtures or differing bits.
 */
void TestInteger(const Computer& computer);

/**
 * @brief Replay all eight types against Warp and then against the verified CPU trace.
 * @param computer Target device.
 * @param input Binary stream positioned at the first result.
 * @param seed Seed for lane-specific random states.
 * @param lanes Total number of programs, divided evenly among eight types.
 * @param steps Number of instructions in each program.
 * @param reference CPU trace retained by the caller across devices.
 * @return Number of unequal 32-bit words.
 * @throws std::runtime_error For an invalid stream, missing CPU trace or dispatch failure.
 */
[[nodiscard]] std::size_t TestIntegerStress(
    const Computer&             computer,
    std::istream&               input,
    std::uint32_t               seed,
    std::uint32_t               lanes,
    std::uint32_t               steps,
    std::vector<std::uint32_t>& reference);

}  // namespace XOS::Parallix

#endif
