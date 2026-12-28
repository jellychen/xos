/**
 * @file linear-blend.h
 * @brief Constructs a linear cross section along two synchronized contact rails.
 * @details Adapted from NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_LINEAR_BLEND_H
#define TS_SOLID_BLEND_LINEAR_BLEND_H

#include "rail-contact.h"

#include <array>
#include <span>

namespace XOS::TS::Solid {

/**
 * @brief One intersection sample after span balancing, in increasing marching order.
 */
struct RailStation {
    /**
     * @brief Common curve parameter, retained as a knot without normalization.
     */
    double parameter_ = 0.;

    /**
     * @brief Contacts on the original supports at V zero and V one, respectively.
     */
    std::array<RailContact, 2> sides_{};
};

/**
 * @brief Lifts both UV traces to cubic rails and joins them with straight segments.
 * @param stations Ordered contacts with first derivatives at each distinct knot.
 * @return Untrimmed cubic by linear sheet, empty on invalid samples or a collapsed section.
 */
[[nodiscard]] Surface LinearBlendSurface(std::span<const RailStation> stations);

}

#endif
