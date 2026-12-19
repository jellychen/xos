/**
 * @file array-translation.h
 * @brief Validates repeated geometry across disjoint or exactly joined translation intervals.
 */

#ifndef TS_SURFACE_MODIFIER_ARRAY_TRANSLATION_H
#define TS_SURFACE_MODIFIER_ARRAY_TRANSLATION_H

#include "mesh-array.h"
#include "base/math/spatial/aabb/bounds.h"

#include <vector>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Tracks exact member translations during one ordered array build.
 * @details The original mesh must remain alive and unchanged until the final check.
 * A failed condition always sends the finished mesh to full geometric inspection.
 */
class ArrayTranslation {
public:

    /**
     * @brief Selects a separating direction and records any required boundary edges.
     * @param source Inspected input, borrowed for this build.
     * @param options Array configuration.
     * @param step Absolute translation per member in model units.
     */
    ArrayTranslation(const Mesh& source, const MeshArray& options, glm::dvec3 step);

    /**
     * @brief Checks actual stored coordinates and the identity of shared seam elements.
     * @param mesh Private mesh through the current member.
     * @param copy Control handle mapping for that member.
     * @param firstVertex First vertex slot allocated by this member.
     * @param firstSide First halfedge slot allocated by this member.
     */
    void Append(const Mesh& mesh, const ArrayCopy& copy, size_t firstVertex, size_t firstSide);

    /**
     * @brief Checks incidence on the whole result and the source geometry at the final scale.
     * @param mesh Complete candidate with linked boundary loops.
     * @return True only when inspection of all repeated interiors can be reused.
     */
    [[nodiscard]] bool Verified(const Mesh& mesh) const;

private:

    /**
     * @brief Borrowed original, per-member step and bounds of the accepted prefix.
     */
    const Mesh&             source_;
    glm::dvec3              step_;
    XOS::TS::Detail::Bounds world_;

    /**
     * @brief Occupied source sides in the incoming plane, empty for separated solids.
     */
    std::vector<Halfedge> seam_;

    /**
     * @brief Number of members checked, including the original. A negative axis disables reuse.
     */
    size_t members_ = 1;
    int    axis_    = -1;
};

}

#endif
