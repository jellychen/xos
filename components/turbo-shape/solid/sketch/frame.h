/**
 * @file frame.h
 * @brief Maps sketch coordinates and circle constraints into world space.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_FRAME_H
#define TS_SOLID_SKETCH_FRAME_H

#include "solid/surface/plane.h"

#include <array>
#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Three world points separated by one third of a turn.
 */
using CircleSamples = std::array<glm::dvec3, 3>;

/**
 * @brief Returns the oriented normal of an orthonormal sketch plane.
 * @param plane Local frame.
 * @return World normal in the order of the plane axes.
 */
[[nodiscard]] glm::dvec3 PlaneNormal(const PlaneForm& plane) noexcept;

/**
 * @brief Maps local coordinates into the sketch plane.
 * @param plane Sketch frame.
 * @param uv Local point.
 * @return World position at zero height.
 */
[[nodiscard]] glm::dvec3 PlanePoint(const PlaneForm& plane, glm::dvec2 uv) noexcept;

/**
 * @brief Compares plane supports independently of orientation.
 * @param a First orthonormal plane.
 * @param b Second orthonormal plane.
 * @return True for parallel normals within 1e-9 and separation at most 1e-6.
 */
[[nodiscard]] bool SamePlane(const PlaneForm& a, const PlaneForm& b) noexcept;

/**
 * @brief Samples a circle on an orthonormal sketch frame.
 * @param frame Frame centered on the circle.
 * @param radius Radius in model units.
 * @param start First polar angle in radians.
 * @return Three points in positive order.
 */
[[nodiscard]] CircleSamples
CirclePoints(const PlaneForm& frame, double radius, double start) noexcept;

/**
 * @brief Reconstructs the three points defining the supporting circle of a sketch arc.
 * @param center Local circle center.
 * @param start First local point.
 * @param plane Orthonormal sketch frame.
 * @return World samples beginning at the supplied point.
 */
[[nodiscard]] CircleSamples
ArcCirclePoints(glm::dvec2 center, glm::dvec2 start, const PlaneForm& plane) noexcept;

}

#endif
