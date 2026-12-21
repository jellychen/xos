/**
 * @file surface.h
 * @brief Checked tessellation sizes and vector conversions shared by procedural surfaces.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_SURFACE_H
#define NXR_RENDER_SCENE_PRIMITIVE_SURFACE_H

#include "../vertex.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief A full angular sweep in radians.
 */
inline constexpr double kTurn = 2 * std::numbers::pi;

/**
 * @brief Largest number of elements accepted by every native draw API.
 */
inline constexpr auto kGeometryDrawLimit = std::uint64_t{std::numeric_limits<int>::max()};

/**
 * @brief Reject a tessellation before allocating if its index count cannot be drawn.
 * @param first Count along the first axis.
 * @param second Count along the second axis.
 * @param elements Elements emitted per cell.
 * @return Number of elements representable by every backend.
 */
[[nodiscard]] inline std::size_t
CheckedElements(std::uint64_t first, std::uint64_t second, std::uint64_t elements = 1) {
    if (second == 0 || first > kGeometryDrawLimit / elements / second) {
        throw std::length_error("Geometry tessellation exceeds the native draw range");
    }
    return static_cast<std::size_t>(first * second * elements);
}

/**
 * @brief Test a dimension used for an extent, radius or distance.
 * @param value Dimension in local units.
 * @return True when the positive dimension is finite.
 */
[[nodiscard]] inline bool Positive(double value) noexcept {
    return value > 0 && std::isfinite(value);
}

/**
 * @brief Check the parameters of sectors and revolutions.
 * @param start Start angle in radians.
 * @param length Positive sweep up to a full turn.
 */
inline void ValidateSweep(double start, double length) {
    // A tiny tolerance accepts the full turn rounded to float by application code.
    if (!std::isfinite(start) || !(length > 0 && length <= kTurn + 1e-6)) {
        throw std::invalid_argument("An angular sweep must be finite and within one turn");
    }
}

/**
 * @brief Sample a periodic grid with an exactly closed full-turn seam.
 * @param start First angular sample in radians.
 * @param length Requested sweep in radians.
 * @param index Current interval endpoint.
 * @param segments Number of intervals.
 * @return Angle suitable for computing the vertex and its normal.
 */
[[nodiscard]] inline double
SweepAngle(double start, double length, unsigned index, unsigned segments) noexcept {
    if (index == segments && std::abs(length - kTurn) <= 1e-6) {
        return start;
    }
    return start + length * (static_cast<double>(index) / segments);
}

/**
 * @brief Convert a public position or normal to double precision for generation.
 * @param value Local coordinate.
 * @return GLM coordinate without loss of precision.
 */
[[nodiscard]] inline glm::dvec3 ToDouble(const Vec3& value) noexcept {
    return {value.x_, value.y_, value.z_};
}

/**
 * @brief Store a generated surface coordinate within the GPU's float domain.
 * @param value Local position, normal or tangent.
 * @return Finite renderer-native coordinate.
 */
[[nodiscard]] inline Vec3 ToCoordinate(const glm::dvec3& value) {
    constexpr auto kLimit = std::numeric_limits<float>::max();
    if (!(std::abs(value.x) <= kLimit && std::abs(value.y) <= kLimit &&
          std::abs(value.z) <= kLimit)) {
        throw std::invalid_argument("Generated geometry coordinates must be finite floats");
    }
    return {static_cast<float>(value.x), static_cast<float>(value.y), static_cast<float>(value.z)};
}

/**
 * @brief Convert planar coordinates to renderer texture attributes.
 * @param u Horizontal coordinate.
 * @param v Coordinate increasing down the surface.
 * @return UV pair in the renderer's top-down convention.
 */
[[nodiscard]] inline Vec2 Uv(double u, double v) {
    constexpr auto kLimit = std::numeric_limits<float>::max();
    if (!(std::abs(u) <= kLimit && std::abs(v) <= kLimit)) {
        throw std::invalid_argument("Generated texture coordinates must be finite floats");
    }
    return {static_cast<float>(u), static_cast<float>(v)};
}

}  // namespace XOS::Nerion::Detail
#endif
