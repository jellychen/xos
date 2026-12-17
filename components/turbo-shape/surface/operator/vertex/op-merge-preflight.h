/**
 * @file op-merge-preflight.h
 * @brief Op merge preflight for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_VERTEX_OP_MERGE_PREFLIGHT_H
#define TS_SURFACE_OPERATOR_VERTEX_OP_MERGE_PREFLIGHT_H

#include "op-merge-plan.h"

#include <cstdint>
#include <span>
#include <vector>

namespace XOS::TS::Surface::VertexOps {

namespace MergeDetail {

/**
 * @brief Reports the first failed topological constraint of a proposed vertex merge.
 */
enum class MergeFailure : std::uint8_t {
    /**
     * @brief No failure was detected.
     */
    NONE,

    /**
     * @brief Missing or inconsistent selection data.
     */
    INVALID_INPUT,

    /**
     * @brief The selection forms more than one connected component.
     */
    DISCONNECTED_SELECTION,

    /**
     * @brief A face boundary would be invalid after merging.
     */
    INVALID_FACE_LOOP,

    /**
     * @brief A face would collapse after merging.
     */
    DEGENERATE_FACE,
};

/**
 * @brief Validates the merge preflight.
 * @param mesh Surface mesh borrowed for the operation.
 * @param selectedMask Selection mask indexed by mesh element.
 * @param mergedVertex Merged vertex.
 * @param mergedPosition Merged position.
 * @param plans Plans.
 * @return Validate merge preflight.
 */
MergeFailure ValidateMergePreflight(
    const Mesh*                   mesh,
    std::span<const std::uint8_t> selectedMask,
    Vertex                        mergedVertex,
    const Point*                  mergedPosition,
    const std::vector<FacePlan>*  plans);

}

}

#endif
