/**
 * @file map.h
 * @brief Constructs and inverts affine placements using GLM column vectors.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_AFFINE_MAP_H
#define TS_SOLID_AFFINE_MAP_H

#include "solid/datum/line.h"

#include <glm/mat2x2.hpp>
#include <glm/mat4x4.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Orientation-preserving planar change of placement.
 */
struct PlaneMotion {
    /**
     * @brief Images of the local X and Y axes in columns.
     */
    glm::dmat2 linear_;

    /**
     * @brief Local translation of the plane origin.
     */
    glm::dvec2 shift_;
};

/**
 * @brief Builds a positive uniform scale about a stationary point.
 * @param center Fixed world point.
 * @param factor Positive scale ratio.
 * @return Finite placement or no result for an invalid scale.
 */
[[nodiscard]] std::optional<glm::dmat4> Scaling(glm::dvec3 center, double factor) noexcept;

/**
 * @brief Inverts an affine placement after testing relative thickness.
 * @param map GLM placement with translation in the last column.
 * @return Inverse or no result for a nonfinite, projective or poorly conditioned map.
 */
[[nodiscard]] std::optional<glm::dmat4> Inverse(const glm::dmat4& map) noexcept;

/**
 * @brief Inverts an affine placement without the relative thickness threshold.
 * @param map GLM placement.
 * @return Finite inverse or no result if nonsingularity cannot be established.
 */
[[nodiscard]] std::optional<glm::dmat4> InverseUnchecked(const glm::dmat4& map) noexcept;

/**
 * @brief Tests for rigid motion including reflections.
 * @param map Placement to inspect.
 * @param axisTolerance Positive axis length and dot product tolerance.
 * @param affineTolerance Positive homogeneous entry tolerance.
 * @return True for a finite rigid placement within the two strict tolerances.
 */
[[nodiscard]] bool
IsRigid(const glm::dmat4& map, double axisTolerance, double affineTolerance) noexcept;

/**
 * @brief Finds the in-plane change from a prior placement to a new placement.
 * @param seen Prior placement.
 * @param now Current placement.
 * @param plane Orthonormal projection frame.
 * @return Linear map and translation or no value for identity, tilt or reversed area.
 */
[[nodiscard]] std::optional<PlaneMotion>
ProjectionMotion(const glm::dmat4& seen, const glm::dmat4& now, const PlaneForm& plane) noexcept;

/**
 * @brief Expresses a world line in the coordinates of a placement.
 * @param frame Local to world mapping.
 * @param line World point and direction.
 * @return Local line or no value for invalid data.
 */
[[nodiscard]] std::optional<DatumLine> LineInFrame(
    const glm::dmat4& frame,
    const DatumLine&  line) noexcept;

/**
 * @brief Carries an axis from a definition through world space into author coordinates.
 * @param definitionToWorld Definition placement.
 * @param worldToAuthor Authoring transform.
 * @param axis Definition point and direction.
 * @return Axis oriented in world space or no value for a collapsed direction.
 */
[[nodiscard]] std::optional<DatumLine> PlacedAxis(
    const glm::dmat4& definitionToWorld,
    const glm::dmat4& worldToAuthor,
    const DatumLine&  axis) noexcept;

/**
 * @brief Computes the translation needed to keep a pivot fixed under a linear map.
 * @param map Placement whose translation is ignored.
 * @param pivot Stationary point.
 * @return Finite displacement or no value on invalid input.
 */
[[nodiscard]] std::optional<glm::dvec3> PivotDisplacement(
    const glm::dmat4& map,
    glm::dvec3        pivot) noexcept;

}

#endif
