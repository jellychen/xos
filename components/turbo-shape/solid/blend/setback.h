/**
 * @file setback.h
 * @brief Rounds a three-edge junction with an explicit vertex setback.
 * @details Adapted from SolidCraft modelling and SMLib fillet corners. See solid/NOTICE.
 */
#ifndef TS_SOLID_BLEND_SETBACK_H
#define TS_SOLID_BLEND_SETBACK_H

#include "solid/topo/body.h"

#include <span>
#include <utility>

namespace XOS::TS::Solid {
/**
 * @brief Applies a constant round or a setback at one selected box vertex.
 * @param body Original stock, never changed.
 * @param picks Ordered world-space edge selections.
 * @param radius Positive rolling radius.
 * @param setbacks Optional corner pick and distance.
 * @return Checked closed body or an invalid handle on failure.
 */
[[nodiscard]] Body FilletSetback(
    const Body&                                    body,
    std::span<const glm::dvec3>                    picks,
    double                                         radius,
    std::span<const std::pair<glm::dvec3, double>> setbacks);
}
#endif
