/**
 * @file official-instancing-dynamic.h
 * @brief Native capture and timing of the r187 animated instance grid.
 */

#ifndef NXR_BENCHMARK_OFFICIAL_INSTANCING_DYNAMIC_H
#define NXR_BENCHMARK_OFFICIAL_INSTANCING_DYNAMIC_H

#include "../../components/nerion/isolated.h"

#include <filesystem>

namespace XOS::Nerion::test {

/**
 * @brief Capture the authored grid at deterministic animation ticks.
 * @param renderer Backend owning the scene and room lighting buffers.
 * @param texture Path to the original edge3.jpg texture.
 * @param standalone Use the standalone path or the retained linear View control.
 * @param fullMatrices Use full transform writes instead of updating only the origins.
 * @return Vertically stacked images of the shared official capture sequence.
 */
[[nodiscard]] Image CaptureOfficialInstancingDynamic(
    Isolated& renderer, const std::filesystem::path& texture, bool standalone, bool fullMatrices);

/**
 * @brief Measure camera and placement updates through GPU completion.
 * @param options Configuration of the native device.
 * @param texture Path to the original edge3.jpg texture.
 * @param standalone Use the standalone path or the retained linear View control.
 * @param fullMatrices Use full transform writes instead of updating only the origins.
 */
void BenchmarkOfficialInstancingDynamic(
    const IsolatedOptions&       options,
    const std::filesystem::path& texture,
    bool                         standalone,
    bool                         fullMatrices);

}  // namespace XOS::Nerion::test
#endif
