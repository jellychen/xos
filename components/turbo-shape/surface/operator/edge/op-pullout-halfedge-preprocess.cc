/**
 * @file op-pullout-halfedge-preprocess.cc
 * @brief Op pullout halfedge preprocess for halfedge mesh.
 */

#include "op-pullout-halfedge-preprocess.h"

#include "base/containers/sparse-mask.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation pullout halfedge
 * preprocess.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is invalid.
 */
OPPulloutHalfedgePreprocess::OPPulloutHalfedgePreprocess(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is invalid");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Checks whether the operation pullout halfedge preprocess contains no elements.
 * @return True when the active range is empty.
 */
bool OPPulloutHalfedgePreprocess::Empty() const {
    return partitions_.empty();
}

/**
 * @brief Retrieves the partitions of the operation pullout halfedge preprocess.
 * @return Borrowed partitions reference, valid while the underlying storage is unchanged.
 */
const std::vector<OPPulloutHalfedgePreprocess::Partition>& OPPulloutHalfedgePreprocess::Partitions()
    const {
    return partitions_;
}

/**
 * @brief Returns an iterator to the first element.
 */
void OPPulloutHalfedgePreprocess::Begin() {
    partitions_.clear();
    halfedges_.clear();
}

/**
 * @brief Adds a connection between the specified endpoints.
 * @param edge Edge to process.
 */
void OPPulloutHalfedgePreprocess::AddEdge(const Edge& edge) {
    if (!related_mesh_->IsValid(edge) || !related_mesh_->IsBoundary(edge)) {
        return;
    }

    auto h0 = related_mesh_->GetHalfedge(edge, 0);
    if (related_mesh_->IsBoundary(h0)) {
        halfedges_.insert(h0);
        return;
    }

    auto h1 = related_mesh_->GetHalfedge(edge, 1);
    if (related_mesh_->IsBoundary(h1)) {
        halfedges_.insert(h1);
        return;
    }
}

/**
 * @brief Completes the current operation pullout halfedge preprocess operation.
 */
void OPPulloutHalfedgePreprocess::End() {
    if (halfedges_.empty()) {
        return;
    }

    XOS::TS::Base::SparseMask mask(false, 1024);

    for (const Halfedge h : halfedges_) {
        if (mask.Get(h.Index())) {
            continue;
        }

        Base::FlatSet<Halfedge> currentSet;
        currentSet.emplace(h);
        auto current = h;
        while (true) {
            auto pref = related_mesh_->PrevHalfedge(current);
            if (!IsHalfedgeInPool(pref)) {
                break;
            }

            if (currentSet.find(pref) != currentSet.end()) {
                break;
            } else {
                current = pref;
            }
        }

        Partition partition;
        while (true) {
            partition.halfedges_.emplace_back(current);
            mask.Set(current.Index(), true);

            auto next = related_mesh_->NextHalfedge(current);
            if (!IsHalfedgeInPool(next)) {
                break;
            }

            if (mask.Get(next.Index())) {
                partition.closed_ = true;
                break;
            } else {
                current = next;
            }
        }

        partitions_.emplace_back(std::move(partition));
    }
}

/**
 * @brief Tests whether the operation pullout halfedge preprocess is halfedge in pool.
 * @param halfedge Directed halfedge in the active mesh.
 * @return True when the operation pullout halfedge preprocess is halfedge in pool.
 */
bool OPPulloutHalfedgePreprocess::IsHalfedgeInPool(const Halfedge& halfedge) const {
    return halfedges_.find(halfedge) != halfedges_.end();
}

}
