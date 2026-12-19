/**
 * @file op-dissolve-coplanar.cc
 * @brief Dissolves coplanar face pairs without cloning the mesh.
 */

#include "op.h"

#include "surface/scoped-recycler.h"
#include <utility>
#include <vector>

namespace XOS::TS::Surface {

/**
 * @brief Compares original adjacent normals before merging the first face pair.
 * @return True after at least one successful local edge removal.
 */
bool Mesh::DissolveCoplanarEdges() {
    /*
     * Only the normal cache can change before a successful removal. Preserve
     * its COW directory if it exists, including stale values on a no-op.
     */
    auto       normals = GetFaceProperty<Normal>("f:normal");
    const bool cached  = bool(normals);
    if (!cached && HasFaceProperty("f:normal")) {
        return false;
    }
    PropertyArray<Normal>::VectorType previous;
    if (cached) {
        previous = normals.Array().data_;
    }
    MakeEffectiveFacesNormal();
    if (!cached) {
        normals = GetFaceProperty<Normal>("f:normal");
    }

    /*
     * Preserve the input comparison order even for nearly coplanar chains.
     * RemoveEdge checks the current two rings before joining them.
     */
    std::vector<Edge> eligible;
    for (auto edge : Edges()) {
        if (IsBoundary(edge)) {
            continue;
        }
        const auto a = GetFace(edge, 0);
        const auto b = GetFace(edge, 1);
        if (Math::Equals(ToGLM(normals[a]), ToGLM(normals[b]))) {
            eligible.push_back(edge);
        }
    }
    const Detail::ScopedRecycler scope(Surface::Detail::ScopedRecycler::Mode::Discard);
    bool                         changed = false;
    for (auto edge : eligible) {
        changed |= RemoveEdge(edge);
    }
    if (!changed) {
        if (cached) {
            normals.Array().data_ = std::move(previous);
        } else {
            RemoveFaceProperty(normals);
        }
    }
    return changed;
}

/**
 * @brief Dissolves interior edges between coplanar faces of the active mesh.
 * @return True if at least one edge was removed.
 */
bool EdgeOps::OP::DissolveCoplanar() {
    return mesh_ && mesh_->DissolveCoplanarEdges();
}

}
