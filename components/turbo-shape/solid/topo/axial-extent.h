/**
 * @file axial-extent.h
 * @brief Reports the measured height interval of a cylindrical face boundary.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_AXIAL_EXTENT_H
#define TS_SOLID_TOPO_AXIAL_EXTENT_H

#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Attained extrema and the result of the control-hull tolerance check.
 */
struct AxialExtent {
    /**
     * @brief Minimum and maximum signed distance from the cylinder frame's origin.
     */
    glm::dvec2 range_{};

    /**
     * @brief False if a subdivision limit prevented certification of the requested tolerance.
     */
    bool within_tolerance_ = false;
};

}

#endif
