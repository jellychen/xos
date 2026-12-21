/**
 * @file overlay.h
 * @brief Overlays the one-sided polygon limits of two solids on a common support.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_BOOLEAN_OVERLAY_H
#define TS_SOLID_BOOLEAN_OVERLAY_H

#include "boolean.h"
#include "solid/construct/section.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Directed arrangement in orthonormal plane coordinates.
 * @details Bits 0 and 1 describe the first operand just behind and ahead of the plane.
 * Bits 2 and 3 do the same for the second operand. Material lies left of a directed edge.
 */
class Overlay {
public:

    /**
     * @brief Maximum number of atomic spans in a single support arrangement.
     */
    static constexpr std::size_t kSpanLimit = 32768;

    /**
     * @brief Starts a fresh arrangement, retaining allocations from the previous plane.
     * @param epsilon Absolute resolution in model units.
     */
    void Reset(double epsilon);

    /**
     * @brief Inserts an endpoint, reusing an existing node within roundoff.
     * @param p Position in the current plane.
     * @return Index in the local vertex table.
     */
    [[nodiscard]] unsigned Node(glm::dvec2 p);

    /**
     * @brief Adds a directed boundary interval to one or more limiting regions.
     * @param a Start node.
     * @param b End node.
     * @param mask Operand and side membership bits.
     */
    void Add(unsigned a, unsigned b, unsigned mask);

    /**
     * @brief Reconstructs the positive and negative oriented faces of a boolean boundary.
     * @param op Material rule.
     * @param result Receives plane-local faces with outward winding on success.
     * @return True for closed, unambiguous boundaries, including no boundary.
     */
    [[nodiscard]] bool Resolve(BoolOp op, std::vector<PlanarFace>& result);

    /**
     * @brief Keeps the exterior of the union of any number of consistently oriented regions.
     * @param result Receives one face per disjoint area with owned holes.
     * @return False on touching components, open boundaries or unresolved crossings.
     */
    [[nodiscard]] bool Unite(std::vector<PlanarFace>& result);

    /**
     * @brief Sweeps orthogonal spans in the first sketch frame, batching equal coordinates.
     * @param sections Validated input loops with normalized winding.
     * @param epsilon Shared spatial uncertainty.
     * @param faces Receives normalized planar components on success.
     * @return No value to fall back to general overlay, false on an invalid material boundary.
     */
    [[nodiscard]] std::optional<bool> UniteOrthogonal(
        std::span<const Section> sections,
        double                   epsilon,
        std::vector<PlanarFace>& faces);

    /**
     * @brief Tests equality of two oriented planar materials without building a difference shell.
     * @return Whether their split boundaries coincide, or no value if splitting failed.
     */
    [[nodiscard]] std::optional<bool> Equivalent();

    /**
     * @brief Returns unscaled coordinates of a local node.
     * @param id Index returned by Node or used in an output ring.
     * @return Planar position in model units.
     */
    [[nodiscard]] glm::dvec2 Position(unsigned id) const noexcept {
        return glm::dvec2(points_[id]);
    }

private:

    /**
     * @brief Finds crossings and subdivides overlapping edges into identical spans.
     * @return False on a resource bound or unresolved intersection.
     */
    [[nodiscard]] bool Intersect();

    /**
     * @brief Reduces coincident spans and verifies conservation at every vertex.
     * @return True if all four limiting regions have closed directed boundaries.
     */
    [[nodiscard]] bool Combine();

    /**
     * @brief Computes the signed face change across each atomic edge.
     * @param op Material selection rule.
     * @return False if outward normals flip across an edge with no intervening void.
     */
    [[nodiscard]] bool Select(BoolOp op);

    /**
     * @brief Local resolution and points in the XY plane for directed contour tracing.
     */
    double                  epsilon_ = 0.;
    std::vector<glm::dvec3> points_;

    /**
     * @brief Directed input edges, then split spans with packed membership by direction.
     */
    std::vector<glm::uvec3> edges_, spans_;

    /**
     * @brief Scratch for sorting nodes, checking directed incidence and tracing each sense.
     */
    std::vector<std::pair<double, unsigned>> order_;
    std::vector<glm::ivec4>                  balance_;
    std::vector<glm::uvec2>                  forward_, reverse_;
};

/**
 * @brief Tests the public operation selector before handling empty or disjoint inputs.
 * @param op Requested boolean.
 * @return True only for the supported set operations.
 */
[[nodiscard]] inline bool ValidOperation(BoolOp op) noexcept {
    return op == BoolOp::UNION || op == BoolOp::INTERSECT || op == BoolOp::CUT;
}

}

#endif
