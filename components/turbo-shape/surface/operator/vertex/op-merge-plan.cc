/**
 * @file op-merge-plan.cc
 * @brief Op merge plan for halfedge mesh.
 */

#include "op-merge-plan.h"

#include <algorithm>
#include <limits>

namespace XOS::TS::Surface::VertexOps {

namespace MergeDetail {

/**
 * @brief Collects the face plans.
 * @param mesh Surface mesh borrowed for the operation.
 * @param selectedMask Selection mask indexed by mesh element.
 * @param plans Plans.
 * @return True if the requested operation succeeds.
 */
bool CollectFacePlans(
    const Mesh*                         mesh,
    const std::span<const std::uint8_t> selectedMask,
    std::vector<FacePlan>*              plans) {
    if (!mesh || !plans || selectedMask.size() < mesh->VerticesSize()) {
        return false;
    }

    plans->clear();
    for (const auto face : mesh->Faces()) {
        plans->emplace_back();
        auto& plan   = plans->back();
        plan.source_ = face;

        bool affected = false;
        for (const auto halfedge : mesh->Halfedges(face)) {
            const auto vertex = mesh->ToVertex(halfedge);
            if (vertex.Index() >= selectedMask.size()) {
                return false;
            }
            plan.source_vertices_.push_back(vertex);
            plan.source_halfedges_.push_back(halfedge);
            affected = affected || selectedMask[vertex.Index()] != 0;
        }

        if (!affected) {
            plans->pop_back();
            continue;
        }
    }

    return true;
}

/**
 * @brief Builds the contracted face loops.
 * @param selectedMask Selection mask indexed by mesh element.
 * @param mergedVertex Merged vertex.
 * @param vertexStamps Vertex stamps.
 * @param plans Plans.
 * @return True on success, false if the input or operation is invalid.
 */
bool BuildContractedFaceLoops(
    const std::span<const std::uint8_t> selectedMask,
    const Vertex                        mergedVertex,
    std::vector<std::uint32_t>*         vertexStamps,
    std::vector<FacePlan>*              plans) {
    if (!mergedVertex.IsValid() || !vertexStamps || !plans ||
        mergedVertex.Index() >= vertexStamps->size()) {
        return false;
    }

    std::uint32_t stamp = 1;
    for (auto& plan : *plans) {
        if (plan.source_vertices_.size() != plan.source_halfedges_.size()) {
            return false;
        }

        plan.result_vertices_.clear();
        plan.result_source_halfedges_.clear();
        plan.result_vertices_.reserve(plan.source_vertices_.size());
        plan.result_source_halfedges_.reserve(plan.source_halfedges_.size());

        /*
         * Collapse each consecutive selected run to one merged vertex. The incoming source
         * halfedge supplies the rebuilt halfedge properties.
         */
        for (size_t index = 0; index < plan.source_vertices_.size(); ++index) {
            const auto sourceVertex   = plan.source_vertices_[index];
            const auto sourceHalfedge = plan.source_halfedges_[index];
            if (sourceVertex.Index() >= selectedMask.size() || !sourceHalfedge.IsValid()) {
                return false;
            }

            const auto mappedVertex =
                selectedMask[sourceVertex.Index()] != 0 ? mergedVertex : sourceVertex;
            if (!plan.result_vertices_.empty() && plan.result_vertices_.back() == mappedVertex) {
                continue;
            }

            plan.result_vertices_.push_back(mappedVertex);
            plan.result_source_halfedges_.push_back(sourceHalfedge);
        }

        if (plan.result_vertices_.size() > 1 &&
            plan.result_vertices_.front() == plan.result_vertices_.back()) {
            plan.result_source_halfedges_.front() = plan.result_source_halfedges_.back();
            plan.result_vertices_.pop_back();
            plan.result_source_halfedges_.pop_back();
        }

        if (stamp == std::numeric_limits<std::uint32_t>::max()) {
            std::fill(vertexStamps->begin(), vertexStamps->end(), 0);
            stamp = 1;
        }

        for (const auto vertex : plan.result_vertices_) {
            if (vertex.Index() >= vertexStamps->size() ||
                (*vertexStamps)[vertex.Index()] == stamp) {
                return false;
            }
            (*vertexStamps)[vertex.Index()] = stamp;
        }
        ++stamp;
    }

    return true;
}

}

}
