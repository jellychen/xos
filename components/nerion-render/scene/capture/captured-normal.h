/**
 * @file captured-normal.h
 * @brief Select the vertex normal precision before shading interpolation.
 */

#ifndef NXR_RENDER_SCENE_CAPTURE_CAPTURED_NORMAL_H
#define NXR_RENDER_SCENE_CAPTURE_CAPTURED_NORMAL_H

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>

namespace XOS::Nerion::Detail {

/**
 * @brief Choose the directional precision applied during vertex expansion.
 */
enum class CapturedNormal {
    /**
     * @brief Preserve transformed components for raster input and geometry exchange.
     */
    FLOAT32,

    /**
     * @brief Resolve the direction on a two-channel, 16-bit octahedral grid.
     */
    OCTAHEDRAL
};

/**
 * @brief Resolve the world-space shading normal once per vertex.
 * @param source Deformed normal after applying the inverse transpose.
 * @param precision Directional precision consumed by the shading pipeline.
 * @return Unmodified input, a decoded unit direction, or zero for the geometric fallback.
 * @see Cigolle et al., A Survey of Efficient Representations for Independent Unit Vectors.
 */
[[nodiscard]] inline glm::vec3 CaptureNormal(glm::vec3 source, CapturedNormal precision) noexcept {
    if (precision == CapturedNormal::FLOAT32) {
        return source;
    }

    /*
     * A zero vertex normal requests flat shading. Projecting it onto the grid
     * would replace this sentinel with a direction near the positive Z axis.
     */
    const float length2 = glm::dot(source, source);
    if (!(length2 > 0.f) || !std::isfinite(length2)) {
        return {};
    }

    /*
     * Project onto the unit octahedron. The small positive bias matches
     * the signed direction grid used for normals stored by the reference.
     * Reflect the lower hemisphere about the diagonal of each quadrant.
     */
    const auto normal = source / std::sqrt(length2);
    const auto scale =
        1.f / (std::abs(normal.x) + std::abs(normal.y) + std::abs(normal.z) + 1.e-6f);
    const auto x = normal.x * scale;
    const auto y = normal.y * scale;
    /*
     * Round to the nearest grid point and return directly to signed space.
     * CPU and GPU hits then interpolate the same three float components.
     */
    const auto quantize = [](float value) {
        constexpr float kLevels = 65535.f;
        const float     code    = std::clamp(value * (kLevels * 0.5f) + 32768.f, 0.f, kLevels);
        return float(static_cast<unsigned>(code)) * (2.f / kLevels) - 1.f;
    };
    /*
     * Unfold negative Z without changing the sign of either coordinate.
     */
    const auto u    = quantize(normal.z < 0 ? std::copysign(1.f - std::abs(y), x) : x);
    const auto v    = quantize(normal.z < 0 ? std::copysign(1.f - std::abs(x), y) : y);
    const auto z    = 1.f - std::abs(u) - std::abs(v);
    const auto fold = std::max(0.f, -z);
    return glm::normalize(glm::vec3{u - std::copysign(fold, u), v - std::copysign(fold, v), z});
}

}  // namespace XOS::Nerion::Detail

#endif
