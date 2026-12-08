/**
 * @file draco-fixture.h
 * @brief Cross-backend capture and regression for Draco glTF geometry.
 */

#ifndef NXR_BENCHMARK_TESTS_DRACO_FIXTURE_H
#define NXR_BENCHMARK_TESTS_DRACO_FIXTURE_H

#include "nerion/core/image.h"

#include <array>
#include <filesystem>
#include <string_view>

namespace XOS::Nerion {
class Isolated;
}

namespace XOS::Nerion::test {

/**
 * @brief Render one Draco or equivalent raw fixture at rest and at a deformed pose.
 * @param renderer Device used to render and read the images.
 * @param filename Filename under the checked-in texture and model fixtures directory.
 * @param skinStates Optional paths for the rest and posed skin inputs and vertex data.
 * @return Rest and deformed color captures in that order.
 */
std::array<Image, 2> CaptureDraco(
    Isolated& renderer, std::string_view filename,
    const std::array<std::filesystem::path, 2>& skinStates = {});

/**
 * @brief Verify Draco containers, triangle strips, shared streams and invalid bitstreams.
 * @param renderer Device used for the comparison with the uncompressed fallback.
 */
void VerifyDraco(Isolated& renderer);

}  // namespace XOS::Nerion::test

#endif
