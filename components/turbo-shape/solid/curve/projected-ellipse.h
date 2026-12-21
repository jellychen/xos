/**
 * @file projected-ellipse.h
 * @brief Describes a complete elliptic image of a circular sketch.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_PROJECTED_ELLIPSE_H
#define TS_SOLID_CURVE_PROJECTED_ELLIPSE_H

#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Carries a full ellipse as a center and two axis dimensions.
 */
struct ProjectedEllipse {
    /**
     * @brief Center and absolute major endpoint in target coordinates.
     */
    glm::dvec2 center_, major_end_;
    /**
     * @brief Positive minor radius.
     */
    double minor_;
};
}

#endif
