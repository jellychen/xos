/**
 * @file op-merge.cc
 * @brief Op merge for halfedge mesh.
 */

#include "op.h"

#include "op-merge-preflight.h"
#include "surface/scoped-recycler.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <cstdint>
#include <vector>

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief Combines the selected elements into one result.
 * @param vertices Vertex data in traversal order.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> OP::Merge(const std::span<const Vertex> vertices) {
    try {
        using MergeDetail::FacePlan;

        if (!mesh_ || vertices.size() < 2) {
            return {};
        }

        std::unordered_set<IndexType> selectedMask;
        selectedMask.reserve(vertices.size());
        for (auto vertex : vertices) {
            if (!mesh_->Available(vertex) || !selectedMask.insert(vertex.Index()).second) {
                return {};
            }
        }
        if (!MergeDetail::ConnectedSelection(*mesh_, vertices.front(), selectedMask)) {
            return {};
        }

        const auto center = CalcCenter(vertices);
        if (!std::isfinite(center.x) || !std::isfinite(center.y) || !std::isfinite(center.z)) {
            return {};
        }
        const Point centerPosition(center.x, center.y, center.z);

        std::vector<FacePlan> plans;
        if (!MergeDetail::CollectFacePlans(mesh_.get(), vertices, &plans)) {
            return {};
        }

        /*
         * Build contracted face plans before allocating or deleting anything, using the next vertex
         * ID as a virtual merged vertex.
         */
        if (mesh_->VerticesSize() >= kMaxIndex - 1) {
            return {};
        }
        const Vertex mergedVertex(static_cast<IndexType>(mesh_->VerticesSize()));
        if (!MergeDetail::BuildContractedFaceLoops(selectedMask, mergedVertex, &plans)) {
            return {};
        }

        /*
         * Contracting the final surface into isolated vertices is a failed edit. Reject it
         * before creating property carriers or detaching any shared pages.
         */
        if (!plans.empty() && plans.size() == mesh_->FacesCount() &&
            std::none_of(plans.begin(), plans.end(), [](const auto& plan) {
                return plan.result_vertices_.size() >= 3;
            })) {
            return {};
        }

        /*
         * Subtract the retired wedges now. Counting the reachable fan alone
         * would miss a second, disconnected component at the same handle.
         */
        std::unordered_map<IndexType, size_t> outside;
        bool                                  touchesBoundary = false;
        for (const auto& plan : plans) {
            for (auto v : plan.source_vertices_) {
                touchesBoundary |= mesh_->IsBoundary(v);
                if (selectedMask.contains(v.Index())) {
                    continue;
                }
                auto [it, fresh] = outside.try_emplace(v.Index(), 0);
                if (fresh) {
                    it->second = mesh_->Valence(v) - mesh_->IsBoundary(v);
                }
                if (!it->second) {
                    return {};
                }
                --it->second;
            }
        }

        const Detail::ScopedRecycler recyclerScope;

        auto       candidate = mesh_->MakeSnapshot();
        const bool merged    = [&]() -> bool {
            Mesh& working = *candidate;
            /*
             * No deletion has happened yet, so the first appended vertex must match the virtual
             * handle that passed preflight validation.
             */
            const auto actualMergedVertex = working.AddVertex(centerPosition);
            if (actualMergedVertex != mergedVertex) {
                return false;
            }
            working.CopyVertexCustomProperties(vertices.front(), mergedVertex);
            if (auto origins =
                    working.GetVertexProperty<Base::VertexStencil>(Base::kVertexStencil)) {
                std::vector<Base::VertexStencil> controls;
                controls.reserve(vertices.size());
                for (auto vertex : vertices) {
                    controls.push_back(origins[vertex]);
                }
                origins.Set(mergedVertex, Base::VertexStencil::Blend(controls));
            }

            /*
             * Safe face deletion may recycle original handles. Temporary elements retain
             * user-defined properties until all replacement elements have been created.
             */
            std::unordered_map<IndexType, Vertex> vertexPropertyCarriers;
            for (const auto& plan : plans) {
                for (const auto vertex : plan.source_vertices_) {
                    if (selectedMask.contains(vertex.Index()) ||
                        vertexPropertyCarriers.contains(vertex.Index())) {
                        continue;
                    }

                    const auto carrier = working.AddVertex(working.GetPosition(vertex));
                    working.CopyVertexCustomProperties(vertex, carrier);
                    vertexPropertyCarriers[vertex.Index()] = carrier;
                }
            }

            std::unordered_map<IndexType, Halfedge> halfedgePropertyCarriers;
            std::vector<Edge>                       edgePropertyCarriers;
            edgePropertyCarriers.reserve(plans.size());
            for (auto& plan : plans) {
                plan.property_carrier_ = working.NewFace();
                working.CopyFaceCustomProperties(plan.source_, plan.property_carrier_);

                for (const auto sourceHalfedge : plan.source_halfedges_) {
                    if (halfedgePropertyCarriers.contains(sourceHalfedge.Index())) {
                        continue;
                    }

                    const auto sourceEdge = working.GetEdge(sourceHalfedge);
                    const auto sourceH0   = working.GetHalfedge(sourceEdge, 0);
                    const auto sourceH1   = working.GetHalfedge(sourceEdge, 1);
                    const auto carrierH0  = working.NewEdge();
                    const auto carrierH1  = working.OppositeHalfedge(carrierH0);
                    working.CopyEdgeCustomProperties(sourceEdge, working.GetEdge(carrierH0));
                    working.CopyHalfedgeCustomProperties(sourceH0, carrierH0);
                    working.CopyHalfedgeCustomProperties(sourceH1, carrierH1);
                    halfedgePropertyCarriers[sourceH0.Index()] = carrierH0;
                    halfedgePropertyCarriers[sourceH1.Index()] = carrierH1;
                    edgePropertyCarriers.push_back(working.GetEdge(carrierH0));
                }
            }

            for (const auto& plan : plans) {
                /*
                 * The replacement faces need the original handles on the patch rim.
                 * A temporary gap between sectors closes when the patch is rebuilt.
                 */
                working.EraseFace(plan.source_, nullptr);
            }

            for (const auto vertex : vertices) {
                if (working.Available(vertex)) {
                    working.DeleteVertex(vertex);
                }
            }

            /*
             * Face deletion can remove an unselected vertex whose entire fan belonged to the
             * rebuilt patch. Restore those vertices and their custom properties.
             */
            std::vector<IndexType> retired;
            for (const auto& [index, count] : outside) {
                if (!working.Available(Vertex(index))) {
                    retired.push_back(index);
                }
            }
            std::sort(retired.begin(), retired.end());
            std::unordered_map<IndexType, Vertex> replacements;
            for (auto index : retired) {
                const auto carrier     = vertexPropertyCarriers.at(index);
                const auto replacement = working.AddVertex(working.GetPosition(carrier));
                working.SetHalfedge(replacement, Halfedge());
                working.CopyVertexCustomProperties(carrier, replacement);
                replacements.emplace(index, replacement);
            }
            std::unordered_map<IndexType, size_t> wedges;
            wedges.emplace(mergedVertex.Index(), 0);
            for (const auto& [index, count] : outside) {
                auto found = replacements.find(index);
                wedges.emplace(found == replacements.end() ? index : found->second.Index(), count);
            }
            for (auto& plan : plans) {
                for (auto& vertex : plan.result_vertices_) {
                    if (auto found = replacements.find(vertex.Index());
                        found != replacements.end()) {
                        vertex = found->second;
                    }
                    if (plan.result_vertices_.size() >= 3) {
                        ++wedges.at(vertex.Index());
                    }
                }
            }

            /*
             * Rebuild complete polygon loops. AddFace() enforces the mesh's general halfedge
             * constraints without assuming triangular faces.
             */
            std::unordered_set<IndexType> copiedEdges;
            for (auto& plan : plans) {
                if (plan.result_vertices_.size() < 3) {
                    continue;
                }

                plan.result_ = working.AddFace(plan.result_vertices_);
                working.CopyFaceCustomProperties(plan.property_carrier_, plan.result_);

                for (size_t index = 0; index < plan.result_vertices_.size(); ++index) {
                    const auto newHalfedge =
                        working.FindHalfedgePointTo(plan.result_, plan.result_vertices_[index]);
                    const auto sourceHalfedge = plan.result_source_halfedges_[index];
                    const auto carrierHalfedge =
                        halfedgePropertyCarriers.at(sourceHalfedge.Index());
                    if (!working.Available(newHalfedge) || !carrierHalfedge.IsValid()) {
                        return false;
                    }

                    working.CopyHalfedgeCustomProperties(carrierHalfedge, newHalfedge);
                    const auto newEdge = working.GetEdge(newHalfedge);
                    if (copiedEdges.insert(newEdge.Index()).second) {
                        working.CopyEdgeCustomProperties(working.GetEdge(carrierHalfedge), newEdge);
                        working.CopyHalfedgeCustomProperties(
                            working.OppositeHalfedge(carrierHalfedge),
                            working.OppositeHalfedge(newHalfedge));
                    }
                }
            }

            /*
             * Property carriers are deliberately outside the surface topology and can now be
             * discarded without invoking topology-changing safeguards.
             */
            for (const auto& plan : plans) {
                working.DeleteFaceUnchecked(plan.property_carrier_);
            }

            for (const auto edge : edgePropertyCarriers) {
                working.DeleteEdgeUnchecked(edge);
            }

            for (const auto& [index, carrier] : vertexPropertyCarriers) {
                working.DeleteVertexUnchecked(carrier);
            }

            for (const auto& [index, count] : wedges) {
                const Vertex v(index);
                if (!MergeDetail::HasOneManifoldFan(&working, v, count) ||
                    (!touchesBoundary && working.IsBoundary(v))) {
                    return false;
                }
            }
            return working.VerticesCount() == mesh_->VerticesCount() - vertices.size() + 1;
        }();

        if (!merged) {
            return {};
        }
        *mesh_ = *candidate;
        return mesh_;
    } catch (...) {
        return {};
    }
}

}
