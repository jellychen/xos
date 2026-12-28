/**
 * @file plane-drop.h
 * @brief Drops a trim whose control polygon leaves the fitted plane domain.
 * @details Adapted from NVIDIA SMLib SmPlane and SmSurfaceDropLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_PLANE_DROP_H
#define TS_SOLID_CONSTRUCT_PLANE_DROP_H

#include "solid/curve/curve.h"
#include "solid/query/planar-chart.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Fits a cubic UV trace without changing the spatial edge.
 * @param curve Original edge on the fitted support.
 * @param forward Direction around the face.
 * @param chart Unit-domain plane chart.
 * @return Piecewise cubic trim or no curve on a failed drop.
 */
[[nodiscard]] std::optional<UVSpline>
DropPlaneTrim(const Curve& curve, bool forward, const PlanarChart& chart);

}

#endif
