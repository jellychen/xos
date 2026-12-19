/**
 * @file mesh-connected-faces-cluster.cc
 * @brief Mesh connected faces cluster for halfedge mesh.
 */

#include "mesh-connected-faces-cluster.h"

#include "operator/selection-marks.h"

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

    Detail::SelectionMarks selected, visited;
    for (size_t i = 0; i < count; ++i) {
        if (mesh->Available(faces[i])) {
            (void)selected.Insert(faces[i].Index());
        }
    }

    /*
     * Reuse the result vector as the breadth-first queue. A shared vertex
     * alone never connects two components. Each selected face is queued once.
     */
    std::vector<MeshConnectedFacesCluster> clusters;
    for (size_t i = 0; i < count; ++i) {
        const auto seed = faces[i];
        if (!selected.Contains(seed.Index()) || !visited.Insert(seed.Index())) {
            continue;
        }
        auto& cluster = clusters.emplace_back();
        cluster.faces_.push_back(seed);
        for (size_t j = 0; j < cluster.faces_.size(); ++j) {
            const auto face = cluster.faces_[j];
            for (const auto side : mesh->Halfedges(face)) {
                const auto neighbor = mesh->GetFace(mesh->OppositeHalfedge(side));
                if (!selected.Contains(neighbor.Index())) {
                    cluster.borders_.emplace(side);
                } else if (visited.Insert(neighbor.Index())) {
                    cluster.faces_.push_back(neighbor);
                }
            }
        }
    }

    return clusters;
}

}
