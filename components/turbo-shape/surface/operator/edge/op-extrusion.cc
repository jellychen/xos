/**
 * @file op-extrusion.cc
 * @brief Extrudes connected boundary strips along their incident surface normals.
 */

#include "op.h"

#include "op-extrusion-context.h"
#include "op-pullout-context.h"
#include "surface/algorithms/normals.h"

#include <cmath>

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Extrudes one open boundary edge and records the generated side face.
 * @param edge Boundary edge with exactly one incident face.
 * @param context Optional preview retained by the caller for later adjustments.
 * @param offset Signed travel along local vertex normals in model units.
 * @return True after committing the new face.
 */
bool OP::Extrusion(const Edge edge, std::shared_ptr<OPExtrusionContext> context, float offset) {
    return Extrusion(&edge, 1, std::move(context), offset);
}

/**
 * @brief Builds an entire selection on a private version before publishing the new rim.
 * @param edges Borrowed boundary handles, with duplicates treated as one selection.
 * @param count Number of handles in the selection.
 * @param context Optional output bound to the active mesh, unchanged on failure.
 * @param offset Signed travel along local vertex normals in model units.
 * @return False for an invalid boundary, missing normal or zero displacement.
 */
bool OP::Extrusion(
    const Edge*                         edges,
    size_t                              count,
    std::shared_ptr<OPExtrusionContext> context,
    float                               offset) {
    if (!mesh_ || !edges || !count || !std::isfinite(offset) || offset == 0 ||
        (context && context->related_mesh_ != mesh_)) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        const auto edge = edges[i];
        if (!mesh_->Available(edge) || mesh_->IsBoundary(mesh_->GetHalfedge(edge, 0)) ==
                                           mesh_->IsBoundary(mesh_->GetHalfedge(edge, 1))) {
            return false;
        }
    }

    /*
     * PullOut partitions open chains and closed rings, preserving winding and
     * allocating a single duplicate at each shared endpoint.
     */
    auto strip = std::make_shared<OPPulloutContext>(mesh_);
    if (!PullOut(edges, count, strip)) {
        return false;
    }
    auto working = std::move(strip->pending_);

    std::vector<OPExtrusionContext::V> moved;
    moved.reserve(strip->vs_.size());
    for (const auto& item : strip->vs_) {
        Vertex source;
        for (const auto adjacent : working->Vertices(item.vertex_)) {
            if (mesh_->Available(adjacent)) {
                source = adjacent;
                break;
            }
        }
        if (!source.IsValid()) {
            return false;
        }

        const auto direction = ToGLM(VertexNormal(*mesh_, source));
        const auto position  = item.start_ + direction * offset;
        if (!(glm::length(direction) > 0) || !std::isfinite(glm::length(position)) ||
            position == item.start_) {
            return false;
        }
        working->CopyVertexCustomProperties(source, item.vertex_);
        working->SetPosition(item.vertex_, Point(position.x, position.y, position.z));
        moved.push_back({item.vertex_, item.start_, direction});
    }

    if (!mesh_->TryCommit(*working)) {
        return false;
    }
    if (context) {
        context->expected_ = std::move(working);
        context->offset_   = offset;
        context->vs_       = std::move(moved);
        context->faces_    = std::move(strip->faces_);
    }
    return true;
}

}
