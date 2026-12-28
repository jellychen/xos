/**
 * @file arc-projection.h
 * @brief Analytic circle and arc projection for quadratic splines.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_ARC_PROJECTION_H
#define TS_SOLID_CURVE_ARC_PROJECTION_H
#include "closest.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Tests a quadratic spline for circularity before using polar conversion.
 * @param curve Quadratic spline over its full native interval.
 * @param target World position.
 * @return Analytic projection if available.
 */
[[nodiscard]] std::optional<XOS::TS::Solid::CurvePoint> DropArc(const Curve& curve, glm::dvec3 target);

}
#endif
