/**
 * @file surface-line-query.h
 * @brief Specifies a bounded tensor intersection in model units.
 * @details C++20 adaptation of NVIDIA SmSurface::GlobalLineIntersect. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_SURFACE_LINE_QUERY_H
#define TS_SOLID_QUERY_SURFACE_LINE_QUERY_H

#include <array>
#include <optional>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Constraints applied before seeding each local line intersection.
 * @details Set only the origin and direction for the complete infinite line.
 */
struct SurfaceLineQuery {
    /**
     * @brief Reference point and nonzero direction, normalized before traversal.
     */
    glm::dvec3 through_{}, direction_{};

    /**
     * @brief Optional U and V intervals, each increasing within the tensor domain.
     */
    std::optional<std::array<glm::dvec2, 2>> bounds_;

    /**
     * @brief Optional increasing signed distances from the origin along the unit direction.
     */
    std::optional<glm::dvec2> interval_;

    /**
     * @brief Return only the first ray solution, using the original ray tolerance.
     */
    bool ray_ = false;

    /**
     * @brief Positive distance tolerance in model units.
     */
    double tolerance_ = 1.e-5;
};

}

#endif
