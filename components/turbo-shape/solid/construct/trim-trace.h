/**
 * @file trim-trace.h
 * @brief Declares the angular trace used to order planar loops.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_TRIM_TRACE_H
#define TS_SOLID_CONSTRUCT_TRIM_TRACE_H

#include "solid/curve/curve.h"

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Tessellates a trimming edge at fifteen degrees and half its five-chord length.
 * @param curve Spatial spline in the natural interval.
 * @param points Destination in native direction including both endpoints.
 * @return True for a complete trace.
 */
[[nodiscard]] bool TraceTrim(const Curve& curve, std::vector<glm::dvec3>& points);
}

}

#endif
