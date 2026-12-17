/**
 * @file op-merge.cc
 * @brief Op merge for halfedge mesh.
 */

#include "op.h"

#include "op-merge-preflight.h"
#include "surface/scoped-recycler.h"

#include <cmath>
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
        using MergeDetail::PolygonMetrics;

        if (!mesh_ || vertices.size() < 2) {
            return {};
        }

        /*
         * Dense masks both reject duplicate handles and keep membership tests contiguous.
         */
        std::vector<Vertex>       selected(vertices.begin(), vertices.end());
        std::vector<std::uint8_t> selectedMask(mesh_->VerticesSize(), 0);
        for (const auto vertex : selected) {
            if (!mesh_->Available(vertex) || selectedMask[vertex.Index()] != 0) {
                return {};
            }
            selectedMask[vertex.Index()] = 1;
        }

        bool sourceWatertight = true;
        for (const auto edge : mesh_->Edges()) {
            if (mesh_->IsBoundary(edge)) {
                sourceWatertight = false;
                break;
            }
        }

        const auto center = CalcCenter(vertices);
        if (!std::isfinite(center.x) || !std::isfinite(center.y) || !std::isfinite(center.z)) {
            return {};
        }
        const Point centerPosition(center.x, center.y, center.z);

        std::vector<FacePlan> plans;
        if (!MergeDetail::CollectFacePlans(mesh_.get(), selectedMask, &plans)) {
            return {};
        }

        /*
         * Build contracted face plans before allocating or deleting anything, using the next vertex
         * ID as a virtual merged vertex.
         */
        if (mesh_->VerticesSize() >= kMaxIndex - 1) {
            return {};
        }
        const Vertex               mergedVertex(static_cast<IndexType>(mesh_->VerticesSize()));
        std::vector<std::uint32_t> vertexStamps(mesh_->VerticesSize() + 1, 0);
        if (!MergeDetail::BuildContractedFaceLoops(
                selectedMask, mergedVertex, &vertexStamps, &plans)) {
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

        const auto preflightFailure = MergeDetail::ValidateMergePreflight(
            mesh_.get(), selectedMask, mergedVertex, &centerPosition, &plans);
        if (preflightFailure != MergeDetail::MergeFailure::NONE) {
            return {};
        }

        const Detail::ScopedRecycler recyclerScope;

        /*
         * Edit the caller-owned mesh directly. COW keeps the snapshot cheap, and the snapshot is
         * restored only when a later validation or topology step fails.
         */
        const auto snapshot = mesh_->MakeSnapshot();

        try {
            const bool merged = [&]() -> bool {
                Mesh& working = *mesh_;

                /*
                 * No deletion has happened yet, so the first appended vertex must match the virtual
                 * handle that passed preflight validation.
                 */
                const auto actualMergedVertex = working.AddVertex(centerPosition);
                if (actualMergedVertex != mergedVertex) {
                    return false;
                }
                working.CopyVertexCustomProperties(selected.front(), mergedVertex);

                /*
                 * Safe face deletion may recycle original handles. Temporary elements retain
                 * user-defined properties until all replacement elements have been created.
                 */
                std::vector<Vertex> vertexPropertyCarriers(snapshot->VerticesSize());
                for (const auto& plan : plans) {
                    for (const auto vertex : plan.source_vertices_) {
                        if (selectedMask[vertex.Index()] != 0 ||
                            vertexPropertyCarriers[vertex.Index()].IsValid()) {
                            continue;
                        }

                        const auto carrier = working.AddVertex(working.GetPosition(vertex));
                        working.CopyVertexCustomProperties(vertex, carrier);
                        vertexPropertyCarriers[vertex.Index()] = carrier;
                    }
                }

                std::vector<Halfedge> halfedgePropertyCarriers(snapshot->HalfedgesSize());
                std::vector<Edge>     edgePropertyCarriers;
                edgePropertyCarriers.reserve(plans.size());
                for (auto& plan : plans) {
                    plan.property_carrier_ = working.NewFace();
                    working.CopyFaceCustomProperties(plan.source_, plan.property_carrier_);

                    for (const auto sourceHalfedge : plan.source_halfedges_) {
                        if (sourceHalfedge.Index() >= halfedgePropertyCarriers.size()) {
                            return false;
                        }
                        if (halfedgePropertyCarriers[sourceHalfedge.Index()].IsValid()) {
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

                for (const auto vertex : selected) {
                    if (working.Available(vertex)) {
                        working.DeleteVertex(vertex);
                    }
                }

                /*
                 * Face deletion can remove an unselected vertex whose entire fan belonged to the
                 * rebuilt patch. Restore those vertices and their custom properties.
                 */
                std::vector<std::uint8_t> needsReplacement(snapshot->VerticesSize(), 0);
                std::vector<Vertex>       replacements(snapshot->VerticesSize());
                for (const auto& plan : plans) {
                    for (const auto vertex : plan.result_vertices_) {
                        if (vertex != mergedVertex && !working.Available(vertex)) {
                            if (vertex.Index() >= needsReplacement.size()) {
                                return false;
                            }
                            needsReplacement[vertex.Index()] = 1;
                        }
                    }
                }

                for (size_t vertexId = 0; vertexId < needsReplacement.size(); ++vertexId) {
                    if (needsReplacement[vertexId] == 0) {
                        continue;
                    }

                    const auto carrier = vertexPropertyCarriers[vertexId];
                    if (!carrier.IsValid()) {
                        return false;
                    }
                    const auto replacement = working.AddVertex(working.GetPosition(carrier));
                    working.SetHalfedge(replacement, Halfedge());
                    working.CopyVertexCustomProperties(carrier, replacement);
                    replacements[vertexId] = replacement;
                }

                for (auto& plan : plans) {
                    for (auto& vertex : plan.result_vertices_) {
                        if (vertex != mergedVertex && vertex.Index() < needsReplacement.size() &&
                            needsReplacement[vertex.Index()] != 0) {
                            vertex = replacements[vertex.Index()];
                        }
                    }
                }

                /*
                 * Rebuild complete polygon loops. AddFace() enforces the mesh's general halfedge
                 * constraints without assuming triangular faces.
                 */
                std::vector<std::uint8_t> copiedEdges(working.EdgesSize(), 0);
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
                        if (sourceHalfedge.Index() >= halfedgePropertyCarriers.size()) {
                            return false;
                        }
                        const auto carrierHalfedge =
                            halfedgePropertyCarriers[sourceHalfedge.Index()];
                        if (!working.Available(newHalfedge) || !carrierHalfedge.IsValid()) {
                            return false;
                        }

                        working.CopyHalfedgeCustomProperties(carrierHalfedge, newHalfedge);
                        const auto newEdge = working.GetEdge(newHalfedge);
                        if (newEdge.Index() >= copiedEdges.size()) {
                            copiedEdges.resize(working.EdgesSize(), 0);
                        }
                        if (copiedEdges[newEdge.Index()] == 0) {
                            copiedEdges[newEdge.Index()] = 1;
                            working.CopyEdgeCustomProperties(
                                working.GetEdge(carrierHalfedge), newEdge);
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

                for (const auto carrier : vertexPropertyCarriers) {
                    if (carrier.IsValid()) {
                        working.DeleteVertexUnchecked(carrier);
                    }
                }

                std::vector<std::uint8_t> touchedVertices(working.VerticesSize(), 0);
                if (mergedVertex.Index() >= touchedVertices.size()) {
                    return false;
                }
                touchedVertices[mergedVertex.Index()] = 1;
                for (const auto& plan : plans) {
                    for (const auto vertex : plan.result_vertices_) {
                        if (vertex.Index() >= touchedVertices.size()) {
                            return false;
                        }
                        touchedVertices[vertex.Index()] = 1;
                    }

                    if (!plan.result_.IsValid()) {
                        continue;
                    }
                    PolygonMetrics resultMetrics;
                    if (!MergeDetail::CalculatePolygonMetrics(
                            &working, plan.result_vertices_, &resultMetrics) ||
                        !MergeDetail::IsNonDegenerate(&resultMetrics)) {
                        return false;
                    }
                }

                /*
                 * Count incident edges globally. Comparing that count with Mesh::Valence() detects
                 * multiple disconnected fans sharing the same vertex handle.
                 */
                std::vector<size_t>       incidentEdges(working.VerticesSize(), 0);
                std::vector<std::uint8_t> mergedNeighbors(working.VerticesSize(), 0);
                for (const auto edge : working.Edges()) {
                    const auto halfedge = working.GetHalfedge(edge, 0);
                    const auto from     = working.FromVertex(halfedge);
                    const auto to       = working.ToVertex(halfedge);
                    if (!working.Available(from) || !working.Available(to) || from == to ||
                        from.Index() >= incidentEdges.size() ||
                        to.Index() >= incidentEdges.size()) {
                        return false;
                    }

                    ++incidentEdges[from.Index()];
                    ++incidentEdges[to.Index()];
                    if (from == mergedVertex) {
                        if (mergedNeighbors[to.Index()] != 0) {
                            return false;
                        }
                        mergedNeighbors[to.Index()] = 1;
                    }
                    if (to == mergedVertex) {
                        if (mergedNeighbors[from.Index()] != 0) {
                            return false;
                        }
                        mergedNeighbors[from.Index()] = 1;
                    }
                }

                for (size_t vertexId = 0; vertexId < touchedVertices.size(); ++vertexId) {
                    if (touchedVertices[vertexId] != 0 &&
                        !MergeDetail::HasOneManifoldFan(
                            &working,
                            Vertex(static_cast<IndexType>(vertexId)),
                            incidentEdges[vertexId])) {
                        return false;
                    }
                }

                if (!working.Available(mergedVertex) ||
                    working.VerticesCount() != snapshot->VerticesCount() - selected.size() + 1) {
                    return false;
                }

                return working.IsManifoldSurface(sourceWatertight);
            }();

            if (!merged) {
                *mesh_ = *snapshot;
                return {};
            }

            return mesh_;
        } catch (...) {
            *mesh_ = *snapshot;
            return {};
        }
    } catch (...) {
        return {};
    }
}

}
