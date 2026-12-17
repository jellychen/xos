/**
 * @file op-pullout-topo-builder.cc
 * @brief Op pullout topo builder for halfedge mesh.
 */

#include "op-pullout-topo-builder.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation pullout topo
 * builder.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh invalid.
 */
OPPulloutTopoBuilder::OPPulloutTopoBuilder(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh invalid");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Evaluates the prepared topology using the supplied positions.
 * @param partitions Partitions.
 * @return True if the requested operation succeeds.
 */
bool OPPulloutTopoBuilder::Exec(
    const std::vector<OPPulloutHalfedgePreprocess::Partition>& partitions) {
    if (partitions.empty()) {
        return false;
    }

    std::vector<Vertex> cachedVertices0;
    std::vector<Vertex> cachedVertices1;

    for (const auto& partition : partitions) {
        if (partition.halfedges_.empty()) {
            continue;
        }

        cachedVertices0.clear();
        cachedVertices1.clear();

        if (!partition.closed_) {
            const auto h      = partition.halfedges_[0];
            const auto vertex = related_mesh_->FromVertex(h);
            const auto v      = related_mesh_->AddVertex(vertex);
            vertices_.emplace_back(v);
            cachedVertices0.emplace_back(vertex);
            cachedVertices1.emplace_back(v);
        }

        for (const auto& h : partition.halfedges_) {
            const auto vertex = related_mesh_->ToVertex(h);
            const auto v      = related_mesh_->AddVertex(vertex);
            vertices_.emplace_back(v);
            cachedVertices0.emplace_back(vertex);
            cachedVertices1.emplace_back(v);
        }

        Vertex fv0;
        Vertex fv1;
        Vertex fv2;
        Vertex fv3;

        if (!partition.closed_) {
            for (size_t i = 0; i < cachedVertices0.size() - 1; ++i) {
                fv0 = cachedVertices0[i];
                fv1 = cachedVertices0[i + 1];
                fv2 = cachedVertices1[i + 1];
                fv3 = cachedVertices1[i];
                faces_.emplace_back(related_mesh_->AddQuad(fv0, fv1, fv2, fv3));
            }
        } else {
            for (size_t i = 0; i < cachedVertices0.size(); ++i) {
                const auto j = (i + 1) % cachedVertices0.size();
                fv0          = cachedVertices0[i];
                fv1          = cachedVertices0[j];
                fv2          = cachedVertices1[j];
                fv3          = cachedVertices1[i];
                faces_.emplace_back(related_mesh_->AddQuad(fv0, fv1, fv2, fv3));
            }
        }
    }

    for (const auto& partition : partitions) {
        if (partition.halfedges_.empty()) {
            continue;
        }

        for (const auto& h : partition.halfedges_) {
            const auto next2 = related_mesh_->NextNHalfedge(h, 2);
            const auto e     = related_mesh_->GetEdge(next2);
            edges_.emplace_back(e);
        }
    }

    return true;
}

/**
 * @brief Creates a new inserted vertices.
 * @return Borrowed new inserted vertices reference, valid while the underlying storage is
 *     unchanged.
 */
const std::vector<Vertex>& OPPulloutTopoBuilder::NewInsertedVertices() const {
    return vertices_;
}

/**
 * @brief Creates a new inserted faces.
 * @return Borrowed new inserted faces reference, valid while the underlying storage is unchanged.
 */
const std::vector<Face>& OPPulloutTopoBuilder::NewInsertedFaces() const {
    return faces_;
}

/**
 * @brief Creates a new border edges.
 * @return Borrowed new border edges reference, valid while the underlying storage is unchanged.
 */
const std::vector<Edge>& OPPulloutTopoBuilder::NewBorderEdges() const {
    return edges_;
}

}
