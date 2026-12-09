/**
 * @file official-instancing-morph.h
 * @brief Instanced animation fixture for the Three.js r187 Horse example.
 */

#ifndef NXR_BENCHMARK_OFFICIAL_INSTANCING_MORPH_H
#define NXR_BENCHMARK_OFFICIAL_INSTANCING_MORPH_H

#include "../../components/nerion/isolated.h"

#include <filesystem>

namespace XOS::Nerion::test {

/**
 * @brief Capture the imported Horse animation at the stock example's deterministic ticks.
 * @param renderer Native device used for the comparison images.
 * @param asset Path to the original Horse.glb.
 * @param shadows Draw native directional shadows or run the matched shadow-free diagnostic.
 * @param mixer Replay the source mixer for each horse as the native control.
 * @param standalone Use the single-scene draw entry point instead of retaining a View.
 * @param cullCasters Whether the horse instances can be culled from the camera pass.
 * @return The three sampled frames in a top-down, vertically stacked image.
 */
[[nodiscard]] Image CaptureOfficialInstancingMorph(
    Isolated&                    renderer,
    const std::filesystem::path& asset,
    bool                         shadows,
    bool                         mixer,
    bool                         standalone,
    bool                         cullCasters);

/**
 * @brief Measure animation and native 3D rendering through GPU completion.
 * @param options Backend and driver selection for the native measurement.
 * @param asset Path to the original Horse.glb.
 * @param shadows Draw native directional shadows or run the matched shadow-free diagnostic.
 * @param mixer Replay the source mixer for each horse as the native control.
 * @param standalone Use the single-scene draw entry point instead of retaining a View.
 * @param cullCasters Whether the horse instances can be culled from the camera pass.
 */
void BenchmarkOfficialInstancingMorph(
    const IsolatedOptions&       options,
    const std::filesystem::path& asset,
    bool                         shadows,
    bool                         mixer,
    bool                         standalone,
    bool                         cullCasters);

}  // namespace XOS::Nerion::test
#endif
