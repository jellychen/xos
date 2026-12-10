/**
 * @file official-soldier.h
 * @brief Native comparison for the Three.js r187 Soldier skeletal blending example.
 */

#ifndef NXR_BENCHMARK_TESTS_OFFICIAL_SOLDIER_H
#define NXR_BENCHMARK_TESTS_OFFICIAL_SOLDIER_H

#include "../../components/nerion/isolated.h"

#include <filesystem>

namespace XOS::Nerion::test {

/**
 * @brief Capture the stock character at idle, walking and both crossfade poses.
 * @param renderer Device used to produce the captures.
 * @param asset Path to Soldier.glb from the pinned Three.js checkout.
 * @return Four top-down frames stacked vertically.
 */
[[nodiscard]] Image CaptureOfficialSoldier(Isolated& renderer, const std::filesystem::path& asset);

/**
 * @brief Measure fixed-tick skeletal animation through complete native frame execution.
 * @param options Selected hardware backend.
 * @param asset Path to the same Soldier.glb used by the browser comparison.
 */
void BenchmarkOfficialSoldier(const IsolatedOptions& options, const std::filesystem::path& asset);

/**
 * @brief Export the scene planner's poses for the same four idle, walk and blend ticks.
 * @param asset Path to the pinned Soldier GLB.
 * @param directory Existing output directory for the numbered skin snapshots.
 */
void WriteOfficialSoldierSkinStates(
    const std::filesystem::path& asset,
    const std::filesystem::path& directory);

/**
 * @brief Capture the stock independent idle, run and walk skeletons at the comparison ticks.
 * @param renderer Native device producing the three images.
 * @param asset Original Soldier.glb.
 * @return Top-down comparison sheet.
 */
[[nodiscard]] Image CaptureOfficialMultipleSoldiers(
    Isolated& renderer, const std::filesystem::path& asset);

/**
 * @brief Measure the same three animated skeletons and their shadows.
 * @param options Native backend selection.
 * @param asset Original Soldier.glb.
 */
void BenchmarkOfficialMultipleSoldiers(
    const IsolatedOptions& options, const std::filesystem::path& asset);

}  // namespace XOS::Nerion::test
#endif
