/**
 * @file region.h
 * @brief Describes a bounded sketch for perpendicular extrusion.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_REGION_H
#define TS_SOLID_CONSTRUCT_REGION_H

#include "solid/surface/plane.h"

#include <vector>
#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief A simple polygon and strictly interior disjoint through holes in model units.
 * @details Either winding and one optional repeated closing point are accepted per ring.
 */
struct Region {
    /**
     * @brief Outer loop in sketch coordinates and optional through-hole loops.
     */
    std::vector<glm::dvec2>              outer_;
    std::vector<std::vector<glm::dvec2>> holes_;

    /**
     * @brief Right-handed sketch frame with orthonormal axes. Defaults to the XY plane.
     */
    PlaneForm frame_;
};

}

#endif
