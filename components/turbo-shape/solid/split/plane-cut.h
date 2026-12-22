/**
 * @file plane-cut.h
 * @brief Shares plane intersection vertices between incident boundary faces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SPLIT_PLANE_CUT_H
#define TS_SOLID_SPLIT_PLANE_CUT_H

#include "contours.h"
#include "solid/topo/body.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Scratch for an immutable planar boundary cut. Prepare once before partitioning.
 */
struct PlaneCut {
    /**
     * @brief Outward cap frame for the back side and its positive unit normal.
     */
    PlaneForm  frame_;
    glm::dvec3 normal_{};

    /**
     * @brief True only for a valid plane missing the interior of the shell.
     */
    bool missed_ = false;

    /**
     * @brief Shared positions, signed plane distances and one optional new vertex per edge.
     */
    std::vector<glm::dvec3>    points_;
    std::vector<double>        distances_;
    std::vector<std::uint32_t> crossing_;

    /**
     * @brief Reused back and front fragments of the current face.
     */
    std::vector<glm::uvec2> negative_, positive_;

    /**
     * @brief Classifies vertices and intersects selected edges just once.
     * @param shell Input planar shell.
     * @param tool Unbounded plane.
     * @param selected Mask indexed by face, empty to select all.
     * @return True for a resolvable plane with vertices strictly on both sides.
     */
    [[nodiscard]] bool Prepare(
        const Boundary&                shell,
        const PlaneForm&               tool,
        std::span<const unsigned char> selected = {});

    /**
     * @brief Refines strict crossings in face order after the common cap loops have closed.
     * @param body Original operand.
     * @return Positive-side positions indexed relative to the first crossing. Negative-side
     * positions replace the corresponding points in the shared table.
     */
    [[nodiscard]] std::vector<glm::dvec3> SectionPoints(const Body& body);

    /**
     * @brief Cancels paired internal edges and appends the closed section contours.
     * @param contours Reusable assembly workspace.
     * @param back Negative faces followed by the output caps.
     * @return False for branching or open boundaries. An empty section appends nothing.
     */
    [[nodiscard]] bool AppendCaps(Contours& contours, std::vector<PlanarFace>& back) const;

    /**
     * @brief Clips one straddling face, including any interior loops.
     * @param shell Boundary holding all uses, including open sheets.
     * @param uses Face uses in global shell order.
     * @param plane Oriented face frame.
     * @param contours Shared scratch for assembling rings.
     * @param back Negative-side output.
     * @param front Positive-side output, may alias back.
     * @return True for two resolvable sets of oriented rings.
     */
    [[nodiscard]] bool Clip(
        const Boundary&          shell,
        std::span<const EdgeUse> uses,
        const PlaneForm&         plane,
        Contours&                contours,
        std::vector<PlanarFace>& back,
        std::vector<PlanarFace>& front);

    /**
     * @brief Partitions a face and its holes or refines the edges of an unselected face.
     * @param body Immutable input.
     * @param id Face index.
     * @param contours Reusable incidence tables.
     * @param back Receives negative-side pieces or the unselected face.
     * @param front Receives positive-side pieces, null for an unselected face.
     * @return True when all resulting boundaries closed.
     */
    [[nodiscard]] bool Partition(
        const Body&              body,
        std::size_t              id,
        Contours&                contours,
        std::vector<PlanarFace>& back,
        std::vector<PlanarFace>* front);
};

/**
 * @brief Returns a normalized oriented frame on a finite nondegenerate plane.
 * @param plane Borrowed input frame with arbitrary axis lengths.
 * @return Orthonormal frame or no value for a degenerate tool.
 */
[[nodiscard]] std::optional<PlaneForm> CutFrame(const PlaneForm& plane) noexcept;

}

#endif
