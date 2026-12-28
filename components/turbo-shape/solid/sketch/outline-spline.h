/**
 * @file outline-spline.h
 * @brief Preserves fit and control spline metadata during outline cleanup.
 * @details C++20 adaptation of SolidCore outline operations. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_OUTLINE_SPLINE_H
#define TS_SOLID_SKETCH_OUTLINE_SPLINE_H

#include <optional>
#include <utility>
#include <vector>
#include <glm/vec2.hpp>

namespace XOS::TS::Solid::Outline {

/**
 * @brief Ordered spline samples or controls, with optional knot and weight arrays.
 */
struct Spline {
    /**
     * @brief Local coordinates in original order.
     */
    std::vector<glm::dvec2> points_;
    /**
     * @brief Control mode, requested degree and whether the ends are periodic.
     */
    bool     control_  = true;
    unsigned degree_   = 3;
    bool     periodic_ = false;
    /**
     * @brief Explicit knots followed by weights. Absence permits reversal in duplicate tests.
     */
    std::optional<std::pair<std::vector<double>, std::vector<double>>> nurbs_;
};
}

#endif
