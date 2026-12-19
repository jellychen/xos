/**
 * @file op-extract.cc
 * @brief Op extract for halfedge mesh.
 */

#include "op.h"

#include "surface/scoped-recycler.h"
#include "op-extract-context.h"

#include <unordered_map>
#include <unordered_set>

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Copies a patch once and records its original coordinates for subsequent translation.
 * @param faces Faces participating in the operation.
 * @param count Number of entries to process.
 * @param context Required session on the active mesh.
 * @return True if the selection is ready for its first displacement.
 */
bool OP::Extract(const Face* faces, size_t count, std::shared_ptr<OPExtractContext> context) {
    if (!mesh_ || !faces || !count || !context || context->related_mesh_ != mesh_) {
        return false;
    }

    /*
     * Read only the original selection, even when appending a disconnected
     * component. Publish all handle remaps together after the last successful face.
     */
    const Surface::Detail::ScopedRecycler scope;
    auto                                  working = mesh_->MakeSnapshot();
    std::unordered_set<IndexType>         selected;
    std::unordered_map<IndexType, Vertex> copies;
    std::vector<Face>                     created;
    std::vector<Vertex>                   loop;
    for (size_t i = 0; i < count; ++i) {
        const auto source = faces[i];
        if (!mesh_->Available(source)) {
            return false;
        }
        if (!selected.insert(source.Index()).second) {
            continue;
        }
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
    /*
     * Copies occupy fresh slots. Two selected sectors touching only at a
     * vertex would leave a second open fan in the extracted patch.
     */
    for (size_t i = mesh_->VerticesSize(); i < working->VerticesSize(); ++i) {
        if (!working->IsManifold(Vertex(i))) {
            return false;
        }
    }
    const size_t       first = mesh_->VerticesSize();
    std::vector<Point> points;
    points.reserve(working->VerticesSize() - first);
    for (size_t i = first; i < working->VerticesSize(); ++i) {
        points.push_back(working->GetPosition(Vertex(i)));
    }
    mesh_->SwapState(*working);
    context->first_vertex_ = first;
    context->starts_       = std::move(points);
    context->faces_        = std::move(created);
    return true;
}

}
