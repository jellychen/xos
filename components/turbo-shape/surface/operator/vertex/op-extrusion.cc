/**
 * @file op-extrusion.cc
 * @brief Op extrusion for halfedge mesh.
 */

#include "op.h"

#include "op-extrusion-face-context.h"

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief Applies the extrusion face operation to the current selection.
 * @param context Shared operation extrusion face context handle.
 * @param percentOffset Relative offset as a fraction of the reference length.
 * @return True if the requested operation succeeds.
 */
bool OP::ExtrusionFace(std::shared_ptr<OPExtrusionFaceContext> context, float percentOffset) {
    if (!mesh_) {
        return false;
    }

    for (auto v : mesh_->Vertices()) {
        if (mesh_->IsIsolated(v)) {
            continue;
        }

        /*
         * Call the extrusion face function with the current vertex and the context and the percent
         * offset.
         */
        ExtrusionFace(v, context, percentOffset);
    }

    return true;
}

/**
 * @brief Applies the extrusion face operation to the current selection.
 * @param vertex Vertex handle in the active mesh.
 * @param context Shared operation extrusion face context handle.
 * @param percentOffset Relative offset as a fraction of the reference length.
 * @return True if the requested operation succeeds.
 */
bool OP::ExtrusionFace(
    const Vertex                            vertex,
    std::shared_ptr<OPExtrusionFaceContext> context,
    float                                   percentOffset) {
    if (!mesh_ || !mesh_->IsValid(vertex) || mesh_->IsDeleted(vertex) ||
        mesh_->IsIsolated(vertex)) {
        return false;
    }

    const auto& positionStart = mesh_->GetPosition(vertex);

    auto h = mesh_->GetHalfedge(vertex);

    Halfedge start;

    auto current = h;

    Halfedge last;

    /*
     * Opposite halfedge pointing at the same vertex as last.
     */
    Halfedge lastToSameVertex;

    while (true) {
        auto next = mesh_->NextHalfedge(mesh_->OppositeHalfedge(current));

        const auto& positionEnd = mesh_->GetPosition(mesh_->ToVertex(current));

        auto newVertexPosition = positionStart * (1 - percentOffset) + positionEnd * percentOffset;

        auto newVertex = mesh_->AddVertex(newVertexPosition);

        /*
         * Insert the new vertex.
         */
        current = mesh_->InsertVertex2(current, newVertex);

        if (!start.IsValid()) {
            start = current;
        }

        if (context) {
            OPExtrusionFaceContext::V v;

            v.vertex_ = newVertex;

            v.start_ = ToGLM(positionStart);

            v.end_ = ToGLM(positionEnd);

            context->vs_.emplace_back(v);

            context->percent_offset_ = percentOffset;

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

    return true;
}

}
