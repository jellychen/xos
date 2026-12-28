/**
 * @file bridge-rail.h
 * @brief Resolves a sequence of picks on the support of a bridge.
 * @details Adapted from SolidCraft bridge. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_BRIDGE_RAIL_H
#define TS_SOLID_HELD_BRIDGE_RAIL_H

#include "solid/topo/body.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Oriented straight span of one open bridge boundary.
 */
struct BridgeRail {
    /**
     * @brief Start, end, planes borrowed from the retained body, and departure direction.
     */
    glm::dvec3                      a_, b_;
    std::array<const PlaneForm*, 2> planes_;
    glm::dvec3                      leave_{};

    /**
     * @brief Chosen incident support for projecting station-specific tangents.
     */
    const PlaneForm* support_ = nullptr;

    /**
     * @brief Arc coordinates in model units.
     */
    double offset_ = 0., length_ = 0.;

    /**
     * @brief Selects a continuous open chain.
     * @param body Retained planar solid.
     * @param picks Edge selection points.
     * @return Ordered chain or empty on unsupported geometry.
     */
    [[nodiscard]] static std::vector<BridgeRail> Pick(
        const Body&                 body,
        std::span<const glm::dvec3> picks);

    /**
     * @brief Projects to a chain of straight segments.
     * @param rail Nonempty open chain.
     * @param point Query point.
     * @return Arc coordinate and point distance.
     */
    [[nodiscard]] static glm::dvec2 Nearest(std::span<const BridgeRail> rail, glm::dvec3 point);

    /**
     * @brief Evaluates the chain and locates its active span.
     * @param rail Nonempty open chain.
     * @param s Distance from its start.
     * @return Point and containing segment.
     */
    [[nodiscard]] static std::pair<glm::dvec3, const BridgeRail*> At(
        std::span<const BridgeRail> rail,
        double                      s);

    /**
     * @brief Chooses the support plane with largest projected departure.
     * @param direction Unit world direction toward the other side or alignment.
     * @param aligned True for explicit oblique alignment.
     * @return True for a usable direction on a support.
     */
    [[nodiscard]] bool Orient(glm::dvec3 direction, bool aligned);

    /**
     * @brief Computes the planar transverse derivative with the native UV metric.
     * @param delta Vector from the first rail to the second.
     * @param chord Station chord length.
     * @return Projected derivative or empty for a singular direction.
     */
    [[nodiscard]] std::optional<glm::dvec3> Tangent(glm::dvec3 delta, double chord) const;
};

}

#endif
