/**
 * @file cube-camera-fixture.h
 * @brief Capture classic reflections from a moving cubemap probe.
 */

#ifndef NXR_BENCHMARK_CUBE_CAMERA_FIXTURE_H
#define NXR_BENCHMARK_CUBE_CAMERA_FIXTURE_H

#include "../../components/nerion/core/image.h"

#include <array>

namespace XOS::Nerion {

class Isolated;

namespace test {

/**
 * @brief Verify cube direction, updates and rollback, then return the two reflection images.
 * @param renderer Device used for both the capture and its reflecting materials.
 * @return Images before and after moving and repainting the captured scene.
 */
[[nodiscard]] std::array<Image, 2> CaptureCubeCamera(Isolated& renderer);

/**
 * @brief Capture material samples lit by the same GPU environment at two exposure states.
 * @param renderer Renderer executing the cube and PBR passes.
 * @param measure Whether to time sustained capture, filter, render and readback.
 * @param faceSize Size of each raw capture face in pixels.
 * @return Initial and updated linear frames.
 */
[[nodiscard]] std::array<Image, 2> CaptureCubeEnvironment(
    Isolated& renderer, bool measure = false, int faceSize = 32);

/**
 * @brief Verify independent live probes and retained Views across successive GPU updates.
 * @param renderer Device shared by the cube probes and their consumers.
 * @return Stacked frames of the original and refreshed View images.
 */
[[nodiscard]] Image CaptureCubeViews(Isolated& renderer);

/**
 * @brief Compare distant and box-projected reflections through two lateral camera positions.
 * @param renderer Device used to capture and sample the same off-screen room.
 * @return Atlas with distant sampling on top and box projection below.
 */
[[nodiscard]] Image CaptureEnvironmentBox(Isolated& renderer);

}  // namespace test
}  // namespace XOS::Nerion

#endif  // NXR_BENCHMARK_CUBE_CAMERA_FIXTURE_H
