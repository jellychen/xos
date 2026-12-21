/**
 * @file operators.h
 * @brief Compare every uniform shader math operation with the local Cycles evaluator.
 */

#ifndef NXR_RENDER_BENCHMARK_NERION_RENDER_OPERATORS_H
#define NXR_RENDER_BENCHMARK_NERION_RENDER_OPERATORS_H

#include <filesystem>

namespace XOS::Nerion::Test {

/**
 * @brief Verify all catalog math operations natively and optionally against a Cycles frame.
 * @param executable Trusted Blender program, or empty for native compilation only.
 * @param report Optional JSON file receiving every linear RGB comparison.
 * @return False if a completed comparison has any channel outside the strict tolerance.
 * @throws std::exception If compilation, evaluation or rendering fails.
 */
[[nodiscard]] bool CheckOperators(
    const std::filesystem::path& executable,
    const std::filesystem::path& report);

}

#endif
