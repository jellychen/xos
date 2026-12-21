/**
 * @file wall-query.h
 * @brief Specifies the mating plane and sampling pattern for a wall scan.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_WALL_QUERY_H
#define TS_SOLID_QUERY_WALL_QUERY_H

#include <cstddef>
#include <span>
#include <utility>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Segment endpoints in mating-plane coordinates.
 */
using WallLine = std::pair<glm::dvec2, glm::dvec2>;

/**
 * @brief Borrowed scan inputs that need only survive the call.
 */
struct WallQuery {
    /**
     * @brief One to 64 coplanar face indices of the retained snapshot.
     */
    std::span<const std::size_t> faces_;

    /**
     * @brief Origin and unit plane axes with their cross product directed into the wall.
     */
    glm::dvec3 origin_{}, x_{1., 0., 0.}, y_{0., 1., 0.};

    /**
     * @brief Longitudinal member direction for enclosure tests across the section.
     */
    glm::dvec3 section_axis_{0., 1., 0.};

    /**
     * @brief Positive search depth and nonnegative clearance before the plane, up to 2000 each.
     */
    double reach_ = 500., front_ = 5.;

    /**
     * @brief Up to 4096 individual locations and 256 ordered scan segments.
     */
    std::span<const glm::dvec2> points_;
    std::span<const WallLine>   lines_;
};

}

#endif
