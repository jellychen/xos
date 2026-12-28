/**
 * @file setback-fit.h
 * @brief Supplies the nonrational boundary curves and projected tangent fields of a setback.
 * @details C++20 adaptation of SMLib SmBSplineSurface::CreateCornerBlend. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_SETBACK_FIT_H
#define TS_SOLID_BLEND_SETBACK_FIT_H

#include "solid/curve/curve.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief A normalized pair of polynomial splines with the original two length measures.
 */
struct SetbackFit {
    /**
     * @brief The boundary and its transverse vector field in the same traversal order.
     */
    Curve curve_, field_;

    /**
     * @brief Original parameter interval and the independent length used by N_FillNSidedHole.
     */
    double domain_, length_;
};

/**
 * @brief Converts one section or rail connector and fits the transverse field along it.
 * @param curve Original unit-domain section or connector.
 * @param start Inward field at the start.
 * @param end Inward field at the end.
 * @param axis Cylinder axis or zero for a planar connector.
 * @param reverse Whether the reference executive traverses the boundary backwards.
 * @return Normalized polynomial input or no value for a singular conversion.
 */
[[nodiscard]] std::optional<SetbackFit>
FitSetback(const Curve& curve, glm::dvec3 start, glm::dvec3 end, glm::dvec3 axis, bool reverse);

}

#endif
