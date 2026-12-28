/**
 * @file setback-fill.h
 * @brief Constructs the common centre and six boundary jets for a setback corner.
 * @details C++20 implementation of SMLib N_FillNSidedHole for orthogonal rounds.
 *          See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_SETBACK_FILL_H
#define TS_SOLID_BLEND_SETBACK_FILL_H

#include "solid/surface/surface.h"

#include <array>
#include <span>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Builds six Coons patches in the cyclic order of their outer edges.
 * @param ring Unit-domain circular or quintic sections alternating with planar joining curves.
 * @param axes Unit vectors directed into the solid along the three selected edges.
 * @return The ordered patches or no value on singular construction.
 */
[[nodiscard]] std::optional<std::array<Surface, 6>> SetbackFill(
    std::span<const Curve, 6>        ring,
    const std::array<glm::dvec3, 3>& axes);

}

#endif
