/**
 * @file op-merge-plan.h
 * @brief Op merge plan for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_VERTEX_OP_MERGE_PLAN_H
#define TS_SURFACE_OPERATOR_VERTEX_OP_MERGE_PLAN_H

#include "op-merge-topology.h"

#include <cstdint>
#include <span>
#include <vector>

namespace XOS::TS::Surface::VertexOps {

namespace MergeDetail {

/**
 * @brief Face plan for vertex editing.
 */
struct FacePlan {
    /**
     * @brief Source.
     */
    Face source_;

    /**
     * @brief Property carrier.
     */
    Face property_carrier_;

    /**
     * @brief Source vertices in storage order.
     */
    std::vector<Vertex> source_vertices_;

    /**
     * @brief Source halfedges in storage order.
     */
    std::vector<Halfedge> source_halfedges_;

    /**
     * @brief Result vertices in storage order.
     */
    std::vector<Vertex> result_vertices_;

    /**
     * @brief Result source halfedges in storage order.
     */
    std::vector<Halfedge> result_source_halfedges_;

    /**
     * @brief Result.
     */
    Face result_;
};

/**
 * @brief Collects the face plans.
 * @param mesh Surface mesh borrowed for the operation.
 * @param selectedMask Selection mask indexed by mesh element.
 * @param plans Plans.
 * @return True if the requested operation succeeds.
 */
bool CollectFacePlans(
    const Mesh*                   mesh,
    std::span<const std::uint8_t> selectedMask,
    std::vector<FacePlan>*        plans);

/**
 * @brief Builds the contracted face loops.
 * @param selectedMask Selection mask indexed by mesh element.
 * @param mergedVertex Merged vertex.
 * @param vertexStamps Vertex stamps.
 * @param plans Plans.
 * @return True on success, false if the input or operation is invalid.
 */
bool BuildContractedFaceLoops(
    std::span<const std::uint8_t> selectedMask,
    Vertex                        mergedVertex,
    std::vector<std::uint32_t>*   vertexStamps,
    std::vector<FacePlan>*        plans);

}

}

#endif
