/**
 * @file trim-mirror.h
 * @brief Preserves the normalized reflection matrix of a planar UV swap.
 * @details Adapted from USD BRep SmAxis2Placement and SmFace. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_TRIM_MIRROR_H
#define TS_SOLID_QUERY_TRIM_MIRROR_H

#include <cmath>
#include <glm/vec2.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Reflects Cartesian UV coordinates in the diagonal of the parameter plane.
 * @param p Original Cartesian control point before the exchange of U and V.
 * @return Mirrored control point including the roundoff of both normalizations.
 */
inline glm::dvec2 MirrorTrim(glm::dvec2 p) noexcept {
    const double x        = 1. / std::sqrt(2.);
    const double z        = x / std::sqrt(x * x + x * x);
    const double diagonal = x * x - z * z, cross = x * x + z * z;
    return {diagonal * p.x + cross * p.y, cross * p.x + diagonal * p.y};
}

}

#endif
