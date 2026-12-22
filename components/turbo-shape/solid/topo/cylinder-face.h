/**
 * @file cylinder-face.h
 * @brief Describes a cylindrical wall using its oriented boundary and analytic frame.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_CYLINDER_FACE_H
#define TS_SOLID_TOPO_CYLINDER_FACE_H

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief An exact cylinder pick independent of the current display tessellation.
 */
struct CylinderFace {
    /**
     * @brief Point on the axis at coordinate zero and its positive unit direction.
     */
    glm::dvec3 axis_point_{}, axis_{};

    /**
     * @brief Analytic radius and axial limits of all boundary edges in model units.
     */
    double     radius_ = 0.;
    glm::dvec2 range_{};

    /**
     * @brief True if the oriented normal points toward the axis, as on a bore.
     */
    bool internal_ = false;

    /**
     * @brief Adds radial error and axial overrun for cylinder selection.
     * @param point World point.
     * @return Nonnegative pick score for a cylinder with unit axis and ordered limits.
     */
    [[nodiscard]] double Off(glm::dvec3 point) const noexcept {
        const auto d = point - axis_point_;
        const auto h = glm::dot(d, axis_);
        return std::abs(glm::length(d - axis_ * h) - radius_) +
               std::max({range_.x - h, h - range_.y, 0.});
    }
};

}

#endif
