/**
 * @file indirect-history-fixture.h
 * @brief Measures diffuse-light variance while the camera moves along a fixed pixel grid.
 */

#ifndef NXR_BENCHMARK_INDIRECT_HISTORY_FIXTURE_H
#define NXR_BENCHMARK_INDIRECT_HISTORY_FIXTURE_H

#include "../../components/nerion/core/image.h"

namespace XOS::Nerion {

class Isolated;
struct IsolatedOptions;

namespace test {

/**
 * @brief Verify history reuse, camera cuts and disocclusion using native offscreen rendering.
 * @param renderer Active offscreen device.
 * @return A side-by-side atlas of the spatial-only and temporal results at the same camera pose.
 */
[[nodiscard]] Image CaptureIndirectHistory(Isolated& renderer);

/**
 * @brief Compare off-camera morph and skeletal blockers with equivalent rigid movement.
 * @param renderer Active offscreen device.
 * @return Pose comparison atlas in linear output encoding.
 */
[[nodiscard]] Image CaptureDeformedWorldVisibility(Isolated& renderer);

/**
 * @brief Measure rigid placement submission with and without off-camera emissive geometry.
 * @param options Device to exercise.
 * @param withEmitters Whether to keep emissive panels in the world-space visibility list.
 * @return Reference image captured outside the timed sequence.
 */
[[nodiscard]] Image BenchmarkIndirectCulling(const IsolatedOptions& options, bool withEmitters);

/**
 * @brief Verify camera pruning keeps offscreen light and shadow inputs through transmission.
 * @param options Native renderer configuration.
 * @return Pixel-exact result with opaque camera packets pruned.
 */
[[nodiscard]] Image CaptureIndirectCameraCulling(const IsolatedOptions& options);

/**
 * @brief Verify off-camera color bleeding, moving visibility, and history after a relay changes.
 * @param renderer Native renderer used to read the fixed poses.
 * @param timing Optional backend configuration for a separate no-readback timing sequence.
 * @return Strip with one and two bounces, shutter poses, and a path requiring a third bounce.
 */
[[nodiscard]] Image CaptureWorldDiffuseBounces(Isolated& renderer,
    const IsolatedOptions* timing = nullptr);

/**
 * @brief Compare an off-camera relay's partial shadow to a more finely authored wall.
 * @param renderer Native offscreen device.
 * @return Rows of coarse, refined and reference light at the same shutter poses.
 */
[[nodiscard]] Image CaptureDiffuseRelayDetail(Isolated& renderer);

}  // namespace test
}  // namespace XOS::Nerion
#endif
