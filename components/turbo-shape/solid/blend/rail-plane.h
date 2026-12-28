/**
 * @file rail-plane.h
 * @brief Represents a planar stock chart with its own extension cache.
 * @details Adapted from NVIDIA USD BRep SmPlane and SmOffsetSurface. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_RAIL_PLANE_H
#define TS_SOLID_BLEND_RAIL_PLANE_H

#include "solid/surface/jet.h"

#include <utility>

#include <glm/vec2.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Tracks one outward-oriented box support through offset and trim queries.
 */
struct RailPlane {
    /**
     * @brief Fixed Cartesian coordinate followed by the two chart directions.
     */
    int axis_, u_, v_;

    /**
     * @brief True when box orientation exchanged the original UV axes.
     */
    bool swapped_;

    /**
     * @brief Plane position on its fixed axis.
     */
    double origin_;

    /**
     * @brief Natural dimensions and current outer knots on the extended patch.
     */
    glm::dvec2 length_, low_{}, high_;

    /**
     * @brief Control coordinates at the two ends of each extended linear span.
     */
    glm::dvec2 first_{}, last_;

    /**
     * @brief Builds an unextended chart for one face of an origin-based box.
     * @param size Positive stock dimensions.
     * @param pick Midpoint on the support.
     * @param axis Cartesian axis normal to this face.
     */
    RailPlane(glm::dvec3 size, glm::dvec3 pick, int axis) noexcept;

    /**
     * @brief Evaluates a straight box trim and its first derivative.
     * @param along Cartesian direction of increasing trim parameter.
     * @param fixed Coordinate on the other chart direction.
     * @param t Native trim parameter in length units.
     * @return Position and tangent in the oriented UV chart.
     */
    [[nodiscard]] std::pair<glm::dvec2, glm::dvec2> Trim(int along, double fixed, double t)
        const noexcept;

    /**
     * @brief Evaluates a support, extending its cache only outside the native rectangle.
     * @param q Oriented UV coordinates.
     * @param radius Inward offset or zero for a contact position only.
     * @return Position and offset derivatives, absent on a singular extension.
     */
    [[nodiscard]] std::optional<SurfaceJet> Evaluate(glm::dvec2 q, double radius) noexcept;

    /**
     * @brief Refines the UV estimate by the planar point solver.
     * @param point Center evaluated on the other offset surface.
     * @param q Initial UV from the projection onto the box edge.
     * @param radius Positive inward offset.
     * @return Refined UV or original estimate when the gap test fails, absent on singularity.
     */
    [[nodiscard]] std::optional<glm::dvec2>
    Project(glm::dvec3 point, glm::dvec2 q, double radius) noexcept;

private:

    /**
     * @brief Maps a control or native parameter pair to the support plane.
     * @param x U coordinate.
     * @param y V coordinate.
     * @return Position in the stock frame.
     */
    [[nodiscard]] glm::dvec3 Point(double x, double y) const noexcept;

    /**
     * @brief Extends one linear span by successive G1R knot insertions.
     * @param axis Chart coordinate to extend.
     * @param value Parameter requiring the extension.
     * @return Whether the requested parameter is covered.
     */
    [[nodiscard]] bool Extend(int axis, double value) noexcept;
};

}

#endif
