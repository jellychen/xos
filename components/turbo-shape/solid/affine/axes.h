/**
 * @file axes.h
 * @brief Builds stable local directions and rotations for placed geometry.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_AFFINE_AXES_H
#define TS_SOLID_AFFINE_AXES_H

#include <array>
#include <optional>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Ordered local X and Y directions.
 */
using PlaneAxes = std::array<glm::dvec3, 2>;

/**
 * @brief Right-handed rotation about a unit direction.
 */
struct AxisTurn {
    /**
     * @brief Oriented unit rotation axis.
     */
    glm::dvec3 axis_;

    /**
     * @brief Signed angle in radians. Parallel rotations retain their winding.
     */
    double angle_;
};

/**
 * @brief Orients a finite undirected axis without changing its magnitude.
 * @param direction Finite direction.
 * @return Direction with the first dominant component positive.
 */
[[nodiscard]] glm::dvec3 CanonicalAxisDirection(glm::dvec3 direction) noexcept;

/**
 * @brief Normalizes and orients an axis.
 * @param direction Axis vector.
 * @param minimum Exclusive lower length bound.
 * @return Canonical unit vector or no value for an invalid length.
 */
[[nodiscard]] std::optional<glm::dvec3> UnitAxisDirection(
    glm::dvec3 direction,
    double     minimum) noexcept;

/**
 * @brief Flips a direction only when its angle to the reference is obtuse.
 * @param direction Vector to orient.
 * @param like Reference vector.
 * @return Original magnitude with matching sense, or no value for degenerate vectors.
 */
[[nodiscard]] std::optional<glm::dvec3> SameSense(glm::dvec3 direction, glm::dvec3 like) noexcept;

/**
 * @brief Measures a signed planar turn with a positive half turn.
 * @param normal Unit plane normal.
 * @param start Initial unit tangent.
 * @param end Final unit tangent.
 * @return Radians or no value for an invalid orthonormal configuration.
 */
[[nodiscard]] std::optional<double>
SignedUnitAngle(glm::dvec3 normal, glm::dvec3 start, glm::dvec3 end) noexcept;

/**
 * @brief Finds orthonormal sketch axes from a direction and a preferred side.
 * @param x Primary direction.
 * @param y Preferred secondary direction, possibly zero.
 * @return Orthonormal axes or no value for a missing first direction.
 */
[[nodiscard]] std::optional<PlaneAxes> OrthonormalAxes(glm::dvec3 x, glm::dvec3 y) noexcept;

/**
 * @brief Removes small coordinates before independently normalizing the two axes.
 * @param x First axis.
 * @param y Second axis.
 * @param noise Nonnegative absolute cutoff.
 * @return Independent unit directions or no value for a collapsed frame.
 */
[[nodiscard]] std::optional<PlaneAxes>
AxisSquaredAxes(glm::dvec3 x, glm::dvec3 y, double noise) noexcept;

/**
 * @brief Finds the least rotation between nonzero directions.
 * @param from Source vector.
 * @param to Target vector.
 * @return Unit axis and angle in zero through pi or no value for invalid vectors.
 */
[[nodiscard]] std::optional<AxisTurn> TurnBetween(glm::dvec3 from, glm::dvec3 to) noexcept;

/**
 * @brief Composes a local rotation followed by a world rotation.
 * @param first Initial rotation.
 * @param world Rotation applied second in world coordinates.
 * @return Combined axis and angle or no value for invalid rotations.
 */
[[nodiscard]] std::optional<AxisTurn> ComposeTurn(
    const AxisTurn& first,
    const AxisTurn& world) noexcept;

}

#endif
