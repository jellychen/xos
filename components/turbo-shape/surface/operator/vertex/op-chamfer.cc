/**
 * @file op-chamfer.cc
 * @brief Op chamfer for halfedge mesh.
 */

#include "op.h"

#include "op-chamfer-context.h"

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief Builds a chamfer for the selection.
 * @param context Shared operation chamfer context handle.
 * @param percentOffset Relative offset as a fraction of the reference length.
 * @return True if the requested operation succeeds.
 */
bool OP::Chamfer(std::shared_ptr<OPChamferContext> context, float percentOffset) {
    if (!mesh_ || !(percentOffset > 0 && percentOffset < 1)) {
        return false;
    }

    for (auto v : mesh_->Vertices()) {
        if (mesh_->IsIsolated(v) || mesh_->IsBoundary(v)) {
            continue;
        }

        /*
         * The original vertex range excludes new corners introduced by earlier cuts.
         */
        Chamfer(v, context, percentOffset);
    }

    return true;
}

/**
 * @brief Builds a chamfer for the selection.
 * @param vertex Vertex handle in the active mesh.
 * @param context Shared operation chamfer context handle.
 * @param percentOffset Relative offset as a fraction of the reference length.
 * @return True if the requested operation succeeds.
 */
bool OP::Chamfer(
    const Vertex                      vertex,
    std::shared_ptr<OPChamferContext> context,
    float                             percentOffset) {
    if (!mesh_ || !(percentOffset > 0 && percentOffset < 1) || !mesh_->Available(vertex) ||
        mesh_->IsBoundary(vertex) || mesh_->IsIsolated(vertex)) {
        return false;
    }

    /*
     * Context.
     */
    if (context) {
        context->percent_offset_ = percentOffset;
    }

    const auto positionStart = mesh_->GetPosition(vertex);

    auto h = mesh_->GetHalfedge(vertex);

    Halfedge start;

    auto current = h;

    Halfedge last;

    /*
     * Opposite halfedge pointing at the same vertex as last.
     */
    Halfedge lastToSameVertex;

    std::vector<Vertex> newVertices;

    while (true) {
        auto next = mesh_->NextHalfedge(mesh_->OppositeHalfedge(current));

        const auto positionEnd = mesh_->GetPosition(mesh_->ToVertex(current));

        auto newVertexPosition = positionStart * (1 - percentOffset) + positionEnd * percentOffset;

        auto newVertex = mesh_->AddVertex(newVertexPosition);

        newVertices.emplace_back(newVertex);

        /*
         * Insert the new vertex.
         */
        current = mesh_->InsertVertex2(current, newVertex);

        if (!start.IsValid()) {
            start = current;
        }

        if (context) {
            OPChamferContext::V v;

            v.vertex_ = newVertex;

            v.start_ = ToGLM(positionStart);

            v.end_ = ToGLM(positionEnd);

            context->vs_.emplace_back(v);

            context->related_mesh_ = mesh_;
        }

        auto tempLast = current;

        auto tempLastToSameVertex = mesh_->OppositeHalfedge(mesh_->NextHalfedge(current));

        if (lastToSameVertex.IsValid() && !mesh_->IsBoundary(lastToSameVertex) &&
            !mesh_->IsBoundary(current)) {
            /*
             * Insert the edge.
             */
            mesh_->InsertEdge(lastToSameVertex, current);
        }

        last = tempLast;

        lastToSameVertex = tempLastToSameVertex;

        current = next;

        if (current == start) {
            if (lastToSameVertex.IsValid() && !mesh_->IsBoundary(lastToSameVertex) &&
                !mesh_->IsBoundary(current)) {
                /*
                 * Insert the edge.
                 */
                mesh_->InsertEdge(lastToSameVertex, current);
            }

            /*
             * Break the loop.
             */
            break;
        }
    }

    /*
     * Reverse new vertices array.
     */
    std::reverse(newVertices.begin(), newVertices.end());

    /*
     * Add face.
     */
    mesh_->DeleteVertex(vertex);
    mesh_->AddFace(newVertices);

    return true;
}

}
