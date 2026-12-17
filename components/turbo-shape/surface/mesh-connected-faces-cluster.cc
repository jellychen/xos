/**
 * @file mesh-connected-faces-cluster.cc
 * @brief Mesh connected faces cluster for halfedge mesh.
 */

#include "mesh-connected-faces-cluster.h"

#include "base/containers/sparse-mask.h"

namespace XOS::TS::Surface {

/**
 * @brief Transfers the mesh connected faces cluster state from another instance.
 * @param other Instance whose contents can be moved.
 */
MeshConnectedFacesCluster::MeshConnectedFacesCluster(MeshConnectedFacesCluster&& other) {
    operator=(std::move(other));
}

/**
 * @brief Replaces the current state by moving from the source instance.
 * @param other Source instance whose state is moved.
 * @return Reference to the updated instance.
 */
MeshConnectedFacesCluster& MeshConnectedFacesCluster::operator=(MeshConnectedFacesCluster&& other) {
    faces_   = std::move(other.faces_);
    borders_ = std::move(other.borders_);
    return *this;
}

/**
 * @brief Checks whether the mesh connected faces cluster contains no elements.
 * @return True when the active range is empty.
 */
bool MeshConnectedFacesCluster::Empty() const {
    return faces_.empty();
}

/**
 * @brief Provides the faces in storage or incident order.
 * @return Range borrowing the stored faces.
 */
const std::vector<Face>& MeshConnectedFacesCluster::Faces() const {
    return faces_;
}

/**
 * @brief Retrieves the borders of the mesh connected faces cluster.
 * @return Borrowed borders reference, valid while the underlying storage is unchanged.
 */
const Base::FlatSet<Halfedge>& MeshConnectedFacesCluster::Borders() const {
    return borders_;
}

/**
 * @brief Discards the current contents.
 */
void MeshConnectedFacesCluster::Clear() {
    faces_.clear();
    borders_.clear();
}

/**
 * @brief Adds the border.
 * @param halfedge Directed halfedge in the active mesh.
 */
void MeshConnectedFacesCluster::AddBorder(Halfedge halfedge) {
    borders_.emplace(halfedge);
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param face Face to process.
 */
void MeshConnectedFacesCluster::AddFace(Face face) {
    faces_.emplace_back(face);
}

/**
 * @brief Computes the divide result for halfedge connectivity.
 * @param mesh Surface mesh borrowed for the operation.
 * @param faces Faces participating in the operation.
 * @param count Number of entries to process.
 * @return Divide.
 */
std::vector<MeshConnectedFacesCluster>
MeshConnectedFacesCluster::Divide(Mesh* mesh, const Face* faces, size_t count) {
    if (!mesh || nullptr == faces || 0 == count) {
        return {};
    }

    XOS::TS::Base::SparseMask faceBitMask(false);
    size_t                    validFacesCount = 0;

    for (size_t i = 0; i < count; ++i) {
        const auto& f = faces[i];
        if (!mesh->Available(f)) {
            continue;
        }
        faceBitMask.Set(f.Index(), true);

        validFacesCount++;
    }

    if (0 == validFacesCount) {
        return {};
    }

    std::vector<MeshConnectedFacesCluster> clusters;

    /*
     * Tracks faces already visited by the component traversal.
     */
    XOS::TS::Base::SparseMask faceBitFlag(false);

    for (size_t i = 0; i < count; ++i) {
        const auto& f = faces[i];
        if (!mesh->Available(f)) {
            continue;
        }

        if (faceBitFlag.Get(f.Index())) {
            continue;
        } else {
            faceBitFlag.Set(f.Index(), true);
        }

        MeshConnectedFacesCluster cluster;

        std::queue<Face> q;
        q.push(f);
        while (!q.empty()) {
            const auto face = q.front();
            q.pop();
            assert(mesh->Available(face));

            cluster.faces_.emplace_back(face);

            for (auto h : mesh->Halfedges(face)) {
                assert(mesh->Available(h));
                auto opposite = mesh->OppositeHalfedge(h);
                assert(mesh->Available(opposite));

                if (mesh->IsBoundary(opposite)) {
                    cluster.borders_.emplace(h);
                    continue;
                }

                auto oppositeFace = mesh->GetFace(opposite);
                assert(mesh->Available(oppositeFace));
                if (!faceBitMask.Get(oppositeFace.Index())) {
                    cluster.borders_.emplace(h);
                    continue;
                }

                if (!faceBitFlag.Get(oppositeFace.Index())) {
                    q.push(oppositeFace);
                    faceBitFlag.Set(oppositeFace.Index(), true);
                    continue;
                }
            }
        }

        if (!cluster.Empty()) {
            clusters.emplace_back(std::move(cluster));
        }
    }

    return clusters;
}

}
