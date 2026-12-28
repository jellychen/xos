/**
 * @file rail-zone.h
 * @brief Checks the spatial contact of a cubic rail with a rational cylinder.
 * @details Zone calculation follows NVIDIA USD BRep SmEdgeuse.cpp. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_RAIL_ZONE_H
#define TS_SOLID_BLEND_RAIL_ZONE_H

#include "solid/surface/surface.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Separates the sampled edge tolerance from a whole-curve distance bound.
 */
struct RailZone {
    /**
     * @brief Native zone and conservative separation, in model units.
     */
    double zone_, bound_;

    /**
     * @brief Intersects an increasing cubic rail with the next radial half-line.
     * @param curve One simple counterclockwise turn.
     * @param direction Ray in the stock plane, less than half a turn from the last station.
     * @param span First control of the current cubic, advanced monotonically.
     * @return Native parameter at the ray or NaN for a malformed cubic chain or cursor.
     */
    [[nodiscard]] static double
    Station(const Curve& curve, const glm::dvec3& direction, std::size_t& span);

    /**
     * @brief Checks the increasing cubic on the local stock cylinder.
     * @param wall Rational four-quarter support.
     * @param rail Spatial spline, oriented counterclockwise.
     * @param trim Matching cubic UV spline in the same direction.
     * @param roundoff Stock-scale allowance for floating point evaluation.
     * @return No result when complete-span agreement cannot be established.
     */
    [[nodiscard]] static std::optional<RailZone>
    Check(const Surface& wall, const Curve& rail, const Curve& trim, double roundoff);
};

}

#endif
