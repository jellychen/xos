/**
 * @file contours.h
 * @brief Traces directed planar boundaries with shared vertex indices.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SPLIT_CONTOURS_H
#define TS_SOLID_SPLIT_CONTOURS_H

#include "solid/topo/planar-face.h"

#include <span>
#include <glm/vec2.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Reusable degree tables for joining clipped fragments into simple face rings.
 * @details Construct once after intersection. Discard the workspace after any failure.
 */
class Contours {
public:

    /**
     * @brief Allocates vertex incidence for one cut.
     * @param points Borrowed original and intersection vertices, stable for this workspace.
     */
    explicit Contours(std::span<const glm::dvec3> points);

    /**
     * @brief Closes line intervals and attaches holes to their smallest enclosing exterior.
     * @param arcs Directed retained boundary fragments, one start per vertex.
     * @param plane Outward face frame.
     * @param line Cutting line direction, or zero for caps already closed.
     * @param faces Destination for completed faces. Discard all results on failure.
     * @return True for disjoint simple cycles with resolvable containment.
     */
    [[nodiscard]] bool Trace(
        std::span<const glm::uvec2> arcs,
        const PlaneForm&            plane,
        const glm::dvec3&           line,
        std::vector<PlanarFace>&    faces);

private:

    /**
     * @brief Coordinates and unique successor and predecessor at each participating corner.
     */
    std::span<const glm::dvec3> points_;
    std::vector<std::uint32_t>  next_, previous_;

    /**
     * @brief Unmatched endpoints ordered by scalar distance along the cutting line.
     */
    std::vector<std::pair<double, std::uint32_t>> ends_;
};

}

#endif
