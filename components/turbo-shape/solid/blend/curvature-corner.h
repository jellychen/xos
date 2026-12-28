/**
 * @file curvature-corner.h
 * @brief Supplies the quintic wall of an NVIDIA setback corner.
 * @details C++20 adaptation of NVIDIA SMLib and SolidCore blend geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_CURVATURE_CORNER_H
#define TS_SOLID_BLEND_CURVATURE_CORNER_H

#include "solid/surface/surface.h"

namespace XOS::TS::Solid {

namespace Detail {

/**
 * @brief Builds the quintic normal section of a stopped round and its axial cubic sweep.
 * @param foot Intersection of the original supports in the setback plane.
 * @param first Vector from the corner to the first rail.
 * @param last Vector from the corner to the second rail.
 * @param step Surviving directed length of the straight edge.
 * @return Normal section in U, axial travel in V, or an invalid surface on failure.
 */
[[nodiscard]] Surface
CurvatureWall(glm::dvec3 foot, glm::dvec3 first, glm::dvec3 last, glm::dvec3 step);

}

}

#endif
