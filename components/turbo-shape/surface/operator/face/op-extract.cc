/**
 * @file op-extract.cc
 * @brief Op extract for halfedge mesh.
 */

#include "op.h"

#include "op-extract-context.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Collects the geometry selected by the provided indices.
 * @param faces Faces participating in the operation.
 * @param count Number of entries to process.
 * @param context Shared operation extract context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::Extract(const Face* faces, size_t count, std::shared_ptr<OPExtractContext> context) {
    if (!mesh_ || !faces || !count || (context && context->related_mesh_ != mesh_)) {
        return false;
    }

    /*
     * Read only the original selection, even when appending a disconnected
     * component. Publish all handle remaps together after the last successful face.
     */
    auto                working = mesh_->MakeSnapshot();
    std::vector<bool>   selected(mesh_->FacesSize());
    std::vector<Vertex> copies(mesh_->VerticesSize());
    std::vector<Face>   created;
    std::vector<Vertex> loop;
    for (size_t i = 0; i < count; ++i) {
        const auto source = faces[i];
        if (!mesh_->Available(source) || selected[source.Index()]) {
            continue;
        }
        selected[source.Index()] = true;
        loop.clear();
        for (const auto vertex : mesh_->Vertices(source)) {
            auto& copy = copies[vertex.Index()];
            if (!copy.IsValid()) {
                copy = working->AddVertex(mesh_->GetPosition(vertex));
                working->CopyVertexCustomProperties(vertex, copy);
            }
            loop.push_back(copy);
        }

        const auto face = working->AddFace(loop);
        if (!working->Available(face)) {
            return false;
        }
        working->CopyFaceCustomProperties(source, face);
        for (const auto side : mesh_->Halfedges(source)) {
            const auto from = copies[mesh_->FromVertex(side).Index()];
            const auto to   = copies[mesh_->ToVertex(side).Index()];
            const auto copy = working->FindHalfedge(from, to);
            if (!working->Available(copy)) {
                return false;
            }
            working->CopyHalfedgeCustomProperties(side, copy);
            working->CopyEdgeCustomProperties(mesh_->GetEdge(side), working->GetEdge(copy));
        }
        created.push_back(face);
    }

    if (created.empty()) {
        return false;
    }
    if (!mesh_->TryCommit(*working)) {
        return false;
    }
    if (context) {
        context->faces_ = std::move(created);
    }
    return true;
}

}
