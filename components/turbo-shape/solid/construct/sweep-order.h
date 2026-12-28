/**
 * @file sweep-order.h
 * @brief Preserves support precedence for direct spatial line extrusions.
 * @details C++20 adaptation of SolidCore stitch selection. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_SWEEP_ORDER_H
#define TS_SOLID_CONSTRUCT_SWEEP_ORDER_H

#include "solid/topo/body.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Retains the first wall of each stitched side edge without changing edge indices.
 */
class SweepOrder {
public:

    /**
     * @brief Builds a normal prism before discarding its original spatial wire.
     * @param region Projected profile, in input ring order.
     * @param height Signed height used by the ordinary prism constructor.
     * @param lines Original straight spans in the same order as the profile.
     * @param direction Original sweep direction.
     * @param distance Requested positive length.
     * @return The checked extrusion or the original construction failure.
     */
    [[nodiscard]] static Body Make(
        const Region&          region,
        double                 height,
        std::span<const Curve> lines,
        glm::dvec3             direction,
        double                 distance);

    /**
     * @brief Reads the two outside uses in their support order.
     * @param body Checked solid.
     * @param edge Local edge index.
     * @return Stored pair for any edge lacking a linear sweep preference.
     */
    [[nodiscard]] static glm::uvec2 Supports(const Body& body, std::size_t edge) noexcept;
};

}

#endif
