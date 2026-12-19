/**
 * @file op-merge-plan.cc
 * @brief Op merge plan for halfedge mesh.
 */

#include "op-merge-plan.h"

#include <algorithm>

namespace XOS::TS::Surface::VertexOps {

namespace MergeDetail {

/**
 * @brief Collects the face plans.
 * @param mesh Surface mesh borrowed for the operation.
 * @param selected Borrowed selection in the original mesh.
 * @param plans Plans.
 * @return True if the requested operation succeeds.
 */
bool CollectFacePlans(
    const Mesh*             mesh,
    std::span<const Vertex> selected,
    std::vector<FacePlan>*  plans) {
    if (!mesh || !plans) {
        return false;
    }

    /*
     * Preserve the source face order for stable handles and property transfer.
     * Work is bounded by the selected fans even on a large disconnected mesh.
     */
    std::vector<Face> faces;
    for (auto vertex : selected) {
        for (auto face : mesh->Faces(vertex)) {
            faces.push_back(face);
        }
    }
    std::sort(faces.begin(), faces.end(), [](Face a, Face b) { return a.Index() < b.Index(); });
    faces.erase(std::unique(faces.begin(), faces.end()), faces.end());
    plans->clear();
    plans->reserve(faces.size());
    for (auto face : faces) {
        auto& plan   = plans->emplace_back();
        plan.source_ = face;
        for (auto side : mesh->Halfedges(face)) {
            plan.source_vertices_.push_back(mesh->ToVertex(side));
            plan.source_halfedges_.push_back(side);
        }
    }
    return !plans->empty();
}

/**
 * @brief Builds the contracted face loops.
 * @param selectedMask Selection mask indexed by mesh element.
 * @param mergedVertex Merged vertex.
 * @param plans Plans.
 * @return True on success, false if the input or operation is invalid.
 */
bool BuildContractedFaceLoops(
    const std::unordered_set<IndexType>& selectedMask,
    const Vertex                         mergedVertex,
    std::vector<FacePlan>*               plans) {
    if (!mergedVertex.IsValid() || !plans) {
        return false;
    }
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
            if (!sourceHalfedge.IsValid()) {
                return false;
            }

            const auto mappedVertex =
                selectedMask.contains(sourceVertex.Index()) ? mergedVertex : sourceVertex;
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

        /*
         * Every other handle is inherited from a simple face. Only the
         * contracted handle could occur twice, from two separated runs.
         */
        if (std::count(plan.result_vertices_.begin(), plan.result_vertices_.end(), mergedVertex) >
            1) {
            return false;
        }
    }

    return true;
}

}

}
