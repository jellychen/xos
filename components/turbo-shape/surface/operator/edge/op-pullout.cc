/**
 * @file op-pullout.cc
 * @brief Links a new strip and records its original boundary positions.
 */

#include "op.h"

#include "surface/scoped-recycler.h"

#include "op-pullout-halfedge-preprocess.h"
#include "op-pullout-context.h"
#include "op-pullout-topo-builder.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Builds the strip on the selected rim before its first transform.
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

    const Surface::Detail::ScopedRecycler scope;
    OPPulloutTopoBuilder                  builder(mesh_);
    if (!builder.Exec(partitions)) {
        return false;
    }

    const auto&                      vertices = builder.NewInsertedVertices();
    std::vector<OPPulloutContext::V> staged;
    staged.reserve(vertices.size());
    for (const auto& v : vertices) {
        OPPulloutContext::V currentVertex;
        currentVertex.vertex_ = v;
        currentVertex.start_  = ToGLM(mesh_->GetPosition(v));
        staged.push_back(currentVertex);
    }
    context->targets_.resize(staged.size());
    context->vertex_slots_ = mesh_->VerticesSize();
    context->vs_           = std::move(staged);
    context->faces_        = std::move(builder.faces_);
    context->edges_        = std::move(builder.edges_);

    return true;
}

}
