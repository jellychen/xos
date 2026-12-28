/**
 * @file setback-coons.h
 * @brief Couples the knot spaces of all six sectors before the Coons construction.
 * @details Adapted from SMLib N_FillNSidedHole. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_SETBACK_COONS_H
#define TS_SOLID_BLEND_SETBACK_COONS_H

#include "solid/surface/surface.h"

#include <array>
#include <span>

namespace XOS::TS::Solid::Detail {

/**
 * @brief One boundary and its unscaled transverse derivative.
 */
struct SetbackSide {
    /**
     * @brief Both normalized curves run in increasing local surface parameter.
     */
    Curve position_, field_;

    /**
     * @brief Linear magnitude adjustment after initial knot compatibility.
     */
    glm::dvec2 scale_;
};

/**
 * @brief Two exterior sides followed by the right and upper radial curves.
 */
using SetbackSector = std::array<SetbackSide, 4>;

/**
 * @brief Makes neighboring sectors compatible and constructs the six Coons tensors.
 * @param sectors Mutable temporary curves in cyclic order.
 * @param rim Original spatial edges before their polynomial fit.
 * @return The surfaces or no value on an unresolvable knot sequence or derivative.
 */
[[nodiscard]] std::optional<std::array<Surface, 6>> CloseSetback(
    std::span<SetbackSector, 6> sectors,
    std::span<const Curve, 6>   rim);

}

#endif
