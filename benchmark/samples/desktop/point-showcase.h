/**
 * @file point-showcase.h
 * @brief Builds a deterministic point cloud for stress testing retained GPU geometry.
 */

#ifndef NXR_SAMPLE_POINT_SHOWCASE_H
#define NXR_SAMPLE_POINT_SHOWCASE_H

#include "nerion/renderable/points.h"

#include <cmath>
#include <numbers>
#include <random>

namespace XOS::Nerion::sample {

/**
 * @brief Share a thin, colored spiral volume in one draw.
 * @param count Number of points to generate and upload at first use.
 * @return Scene node ready to add and rotate.
 */
[[nodiscard]] inline std::shared_ptr<Points> MakePointShowcase(unsigned count) {
    // Sampling this shape happens once before frame measurements. Rotation changes only its matrix.
    std::minstd_rand                      random{27};
    std::uniform_real_distribution<float> sample{0.0f, 1.0f};
    std::vector<PointVertex>              vertices;
    vertices.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
        const float radial = sample(random);
        const float radius = 1.45f * std::sqrt(radial);
        const float phase  = (float(i % 5) / 5) * 2 * std::numbers::pi_v<float> + radius * 2.8f;
        const float angle  = phase + (sample(random) - 0.5f) * (0.3f + radius * 0.65f);
        const float depth  = (sample(random) - 0.5f) * (0.5f - 0.32f * radial);
        vertices.push_back({
            {radius * std::cos(angle), radius * std::sin(angle) * 0.75f, depth},
            {0.95f - radial * 0.69f, 0.36f + radial * 0.36f, 0.1f + radial * 0.79f, 1}
        });
    }
    PointsMaterial style;
    style.size_             = 0.5f;
    style.size_attenuation_ = false;
    style.vertex_colors_    = true;
    return std::make_shared<Points>(std::make_shared<const Geometry>(std::move(vertices)), style);
}

}  // namespace XOS::Nerion::sample
#endif
