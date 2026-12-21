/**
 * @file rotational-sweep.h
 * @brief Assembles shared rims, generators and end faces in a normalized meridian chart.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_ROTATIONAL_SWEEP_H
#define TS_SOLID_CONSTRUCT_ROTATIONAL_SWEEP_H

#include "section.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Builds the boundary of a checked region without creating a same-face seam.
 * @param section Normalized radius and height loops with the level-zero frame.
 * @param angle Positive sweep angle in radians.
 * @param curves Optional rational meridians in local radius, height and zero coordinates.
 * @return Verified single shell or an invalid handle.
 */
[[nodiscard]] Body RotationalSweep(
    const Section&                        section,
    double                                angle,
    std::span<const std::optional<Curve>> curves = {});
}

#endif
