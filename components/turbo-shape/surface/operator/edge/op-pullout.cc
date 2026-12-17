/**
 * @file op-pullout.cc
 * @brief Stages a new boundary strip without publishing coincident corners.
 */

#include "op.h"

#include "op-pullout-halfedge-preprocess.h"
#include "op-pullout-context.h"
#include "op-pullout-topo-builder.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Prepares a private strip for the first valid transform on the returned context.
 * @param edges Edges participating in the operation.
 * @param count Number of entries to process.
 * @param context Shared operation pullout context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::PullOut(const Edge* edges, size_t count, std::shared_ptr<OPPulloutContext> context) {
    if (!mesh_ || !edges || count == 0 || !context || context->related_mesh_ != mesh_) {
        return false;
    }

    OPPulloutHalfedgePreprocess preprocessor(mesh_);
    preprocessor.Begin();
    for (size_t i = 0; i < count; ++i) {
        if (!mesh_->Available(edges[i]) || !mesh_->IsBoundary(edges[i])) {
            return false;
        }
        preprocessor.AddEdge(edges[i]);
    }
    preprocessor.End();
    if (preprocessor.Empty()) {
        return false;
    }

    const auto& partitions = preprocessor.Partitions();
    if (partitions.empty()) {
        return false;
    }

    /*
     * Before the first drag every bridge corner coincides with its source rim.
     * Build this intermediate state on a private COW branch.
     */
    auto                 candidate = mesh_->MakeSnapshot();
    OPPulloutTopoBuilder builder(candidate);
    if (!builder.Exec(partitions)) {
        return false;
    }

    const auto&                      vertices = builder.NewInsertedVertices();
    std::vector<OPPulloutContext::V> staged;
    staged.reserve(vertices.size());
    for (const auto& v : vertices) {
        OPPulloutContext::V currentVertex;
        currentVertex.vertex_ = v;
        currentVertex.start_  = ToGLM(candidate->GetPosition(v));
        staged.push_back(currentVertex);
    }
    if (staged.empty() || builder.faces_.size() != count) {
        return false;
    }
    for (const auto face : builder.faces_) {
        if (!candidate->Available(face)) {
            return false;
        }
    }
    context->expected_ = mesh_->MakeSnapshot();
    context->pending_  = std::move(candidate);
    context->vs_       = std::move(staged);
    context->faces_    = std::move(builder.faces_);
    context->edges_    = std::move(builder.edges_);

    return true;
}

}
