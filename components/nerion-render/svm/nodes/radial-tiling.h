/**
 * @file radial-tiling.h
 * @brief Local coordinates of a rounded polygon sector.
 */

#ifndef NXR_RENDER_BACKEND_NATIVE_RADIAL_TILING_H
#define NXR_RENDER_BACKEND_NATIVE_RADIAL_TILING_H

#include <glm/vec2.hpp>

namespace XOS::Nerion::Detail {

struct Inputs;

/**
 * @brief Resolve the four segment outputs from one angular partition.
 */
struct RadialSegment {
    /**
     * @brief Outward radial distance and signed or normalized tangential coordinate.
     */
    glm::vec2 coordinates_{};

    /**
     * @brief Counterclockwise sector index from the positive X axis.
     */
    float id_{};

    /**
     * @brief Tangential half-width at unit radius and bisector rotation in radians.
     */
    float width_{}, rotation_{};

    /**
     * @brief Component mask for a rounded boundary with no real intersection.
     */
    unsigned missing_{};
};

/**
 * @brief Remap a point to its local sector of a regular or fractional polygon.
 * @param inputs Linked side count, rounding and normalization mode.
 * @param point Cartesian position relative to the polygon center.
 * @return Coordinates, index, width and rotation of the enclosing sector.
 * @throws std::domain_error For unresolved controls or nonfinite geometry.
 */
[[nodiscard]] RadialSegment RadialPattern(const Inputs& inputs, glm::vec2 point);

}  // namespace XOS::Nerion::Detail

#endif
