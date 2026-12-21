/**
 * @file options.h
 * @brief Configures display refinement independently from analytic geometry tolerances.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TESSELLATION_OPTIONS_H
#define TS_SOLID_TESSELLATION_OPTIONS_H

#include <array>
#include <cstddef>
#include <optional>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Sampling and output limits for one rectangular parameter domain.
 */
struct TessellationOptions {
    /**
     * @brief Maximum sampled chord deviation in model units.
     */
    double tolerance_ = .01;

    /**
     * @brief Minimum intervals along U and V before knot and curvature refinement.
     */
    std::array<unsigned, 2> segments_{1, 1};

    /**
     * @brief Stop without publishing a partial mesh when exceeding the triangle budget.
     */
    std::size_t max_triangles_ = 2'000'000;

    /**
     * @brief Optional finite U and V intervals, required for an unbounded plane.
     */
    std::optional<std::array<glm::dvec2, 2>> bounds_;

    /**
     * @brief Origin subtracted before float conversion for a large world offset.
     */
    glm::dvec3 origin_{};
};

}

#endif
