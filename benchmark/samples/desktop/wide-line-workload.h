/**
 * @file wide-line-workload.h
 * @brief Identical source geometry and camera for presented and offscreen coarse-line timing.
 */

#ifndef NXR_BENCHMARK_WIDE_LINE_WORKLOAD_H
#define NXR_BENCHMARK_WIDE_LINE_WORKLOAD_H

#include "../../../components/nerion/core/pixel-size.h"
#include "../../../components/nerion/renderable/line-2.h"
#include "../../../components/nerion/scene/camera/orthographic.h"
#include "../../../components/nerion/scene/scene.h"

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

namespace XOS::Nerion::sample {

/**
 * @brief Fixed physical target size used by both native fixtures and the Three.js reference.
 */
inline constexpr PixelSize kWideLineWorkloadSize{768, 512};

/**
 * @brief Instance count of the dense, short-stroke workload.
 */
inline constexpr std::size_t kWideLineWorkloadCount = 1000000;

/**
 * @brief Physical width of a stroke in the dense workload.
 */
inline constexpr float kWideLineWorkloadWidth = 1.75f;

/**
 * @brief Add the deterministic instanced workload in a single scene node.
 * @param scene Destination scene reused by all frames of a measurement.
 * @param count Number of authored instances. Small runs use longer and wider strokes.
 * @param spread Distribute contiguous groups across multiple View-width bands.
 * @param bands Number of bands to use when spread is enabled.
 * @return The added line node, so tests can compare material variants on the same geometry.
 */
[[nodiscard]] inline std::shared_ptr<Line2>
AddWideLineWorkload(Scene& scene, std::size_t count, bool spread, unsigned bands = 16) {
    const bool               dense  = count >= kWideLineWorkloadCount;
    const float              length = dense ? 2.25f : 26.25f;
    const float              rise   = dense ? 1.75f : 11.75f;
    std::vector<LineSegment> segments;
    segments.reserve(count);
    // Keep placement and submission order in sync with three-wide-lines-bench.mjs.
    for (std::size_t i = 0; i < count; ++i) {
        const auto  band = spread ? (i / 8192) % bands : 0;
        const float x =
            float(band * kWideLineWorkloadSize.width_ + (i * 73 + i / 488) % 738) + 0.25f;
        const float y = float((i * 53 + i / 738) % 488) + 0.25f;
        const float z = -float(i % 7) * 0.03125f;
        segments.push_back({
            {         x,                          y, z},
            {x + length, y + (i % 2 ? rise : -rise), z}
        });
    }

    LineMaterial style;
    style.color_       = {0.6f, 0.8f, 0.4f, 1};
    style.width_       = dense ? kWideLineWorkloadWidth : 9.25f;
    style.dash_size_   = dense ? 1.25f : 9.5f;
    style.gap_size_    = dense ? 0.875f : 4.25f;
    style.antialias_   = true;
    style.depth_write_ = false;
    auto lines =
        std::make_shared<Line2>(std::make_shared<const Geometry>(std::move(segments)), style);
    scene.SetMsaaSamples(1);
    scene.Add(lines);
    return lines;
}

/**
 * @brief Map one world unit to one physical pixel with the fixed workload extent.
 * @return Camera at the same pose used by the browser reference.
 */
[[nodiscard]] inline OrthographicCamera WideLineWorkloadCamera() {
    OrthographicCamera camera{
        0,
        static_cast<float>(kWideLineWorkloadSize.width_),
        static_cast<float>(kWideLineWorkloadSize.height_),
        0,
        0.1f,
        20};
    camera.position_.z_ = 4;
    return camera;
}

}  // namespace XOS::Nerion::sample
#endif
