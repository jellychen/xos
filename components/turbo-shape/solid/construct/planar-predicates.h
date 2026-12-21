/**
 * @file planar-predicates.h
 * @brief Filtered signs for planar orientation and Delaunay decisions.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_PLANAR_PREDICATES_H
#define TS_SOLID_CONSTRUCT_PLANAR_PREDICATES_H

#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Determines which side of an oriented line contains a point.
 * @param a Line start.
 * @param b Line end.
 * @param c Test point.
 * @return Positive for left, zero for collinear, negative for right.
 */
[[nodiscard]] double Orientation(glm::dvec2 a, glm::dvec2 b, glm::dvec2 c) noexcept;

/**
 * @brief Tests the open circumdisk without breaking ties on cocircular inputs.
 * @param a First triangle vertex.
 * @param b Second triangle vertex.
 * @param c Third triangle vertex.
 * @param d Query vertex.
 * @return True for a positive oriented incircle determinant.
 */
[[nodiscard]] bool InCircle(glm::dvec2 a, glm::dvec2 b, glm::dvec2 c, glm::dvec2 d) noexcept;
}

}

#endif
