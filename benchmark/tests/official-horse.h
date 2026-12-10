/**
 * @file official-horse.h
 * @brief Compare the original uninstanced Three.js morph animation.
 */

#ifndef NXR_BENCHMARK_OFFICIAL_HORSE_H
#define NXR_BENCHMARK_OFFICIAL_HORSE_H

#include "../../components/nerion/isolated.h"

#include <filesystem>

namespace XOS::Nerion::test {

/**
 * @brief Capture the original Horse.glb scene at three deterministic poses.
 * @param renderer Backend used for rendering and readback.
 * @param asset Original official Horse.glb path.
 * @return Top-down comparison sheet.
 */
[[nodiscard]] Image CaptureOfficialHorse(Isolated& renderer, const std::filesystem::path& asset);

/**
 * @brief Measure camera and morph updates through completion of the official horse frame.
 * @param options Backend used for the timing run.
 * @param asset Original official Horse.glb path.
 */
void BenchmarkOfficialHorse(const IsolatedOptions& options, const std::filesystem::path& asset);

}  // namespace XOS::Nerion::test

#endif
