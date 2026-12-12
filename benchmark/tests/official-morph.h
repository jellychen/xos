/**
 * @file official-morph.h
 * @brief Native captures of Three.js r187 deformation examples.
 */

#ifndef NXR_BENCHMARK_OFFICIAL_MORPH_H
#define NXR_BENCHMARK_OFFICIAL_MORPH_H

#include "../../components/nerion/isolated.h"

#include <filesystem>

namespace XOS::Nerion::test {

/**
 * @brief Select the original geometry, animation and camera for a comparison.
 */
enum class OfficialMorph {
    /**
     * @brief Two absolute position targets on a subdivided box.
     */
    BOX,

    /**
     * @brief Shared influences across a glTF triangle mesh and point sprites.
     */
    SPHERE,

    /**
     * @brief Skeletal walking clip with manual facial control.
     */
    ROBOT,

    /**
     * @brief Compressed 52-channel face capture lit by a room probe.
     */
    FACE,
};

/**
 * @brief Capture the same three poses as the stock browser page.
 * @param renderer Selected native backend.
 * @param sample Original example to replay.
 * @param examples Root directory of the pinned r187 assets.
 * @return Three sampled frames stacked vertically.
 */
Image CaptureOfficialMorph(
    Isolated&                    renderer,
    OfficialMorph                sample,
    const std::filesystem::path& examples);

/**
 * @brief Measure complete animation and draw submissions after loading the asset.
 * @param options Backend and device configuration.
 * @param sample Original example to replay.
 * @param examples Root directory of the pinned r187 assets.
 */
void BenchmarkOfficialMorph(
    const IsolatedOptions&       options,
    OfficialMorph                sample,
    const std::filesystem::path& examples);

}  // namespace XOS::Nerion
#endif
