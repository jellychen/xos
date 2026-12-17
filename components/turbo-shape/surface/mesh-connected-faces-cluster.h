/**
 * @file mesh-connected-faces-cluster.h
 * @brief Mesh connected faces cluster for halfedge mesh.
 */

#ifndef TS_SURFACE_MESH_CONNECTED_FACES_CLUSTER_H
#define TS_SURFACE_MESH_CONNECTED_FACES_CLUSTER_H

#include "base/require.h"
#include "base/containers/flat-set.h"
#include "base/containers/noncopyable.h"
#include "mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Mesh connected faces cluster for halfedge connectivity.
 */
class MeshConnectedFacesCluster final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the mesh connected faces cluster with its default state.
     */
    MeshConnectedFacesCluster() = default;

    /**
     * @brief Transfers the mesh connected faces cluster state from another instance.
     * @param other Instance whose contents can be moved.
     */
    MeshConnectedFacesCluster(MeshConnectedFacesCluster&& other);

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    MeshConnectedFacesCluster& operator=(MeshConnectedFacesCluster&& other);

    /**
     * @brief Checks whether the mesh connected faces cluster contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Retrieves the borders of the mesh connected faces cluster.
     * @return Borrowed borders reference, valid while the underlying storage is unchanged.
     */
    const Base::FlatSet<Halfedge>& Borders() const;

    /**
     * @brief Provides the faces in storage or incident order.
     * @return Range borrowing the stored faces.
     */
    const std::vector<Face>& Faces() const;

    /**
     * @brief Discards the current contents.
     */
    void Clear();

    /**
     * @brief Adds the border.
     * @param halfedge Directed halfedge in the active mesh.
     */
    void AddBorder(Halfedge halfedge);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param face Face to process.
     */
    void AddFace(Face face);

    /**
     * @brief Computes the divide result for halfedge connectivity.
     * @param mesh Surface mesh borrowed for the operation.
     * @param faces Faces participating in the operation.
     * @param count Number of entries to process.
     * @return Divide.
     */
    static std::vector<MeshConnectedFacesCluster>
    Divide(Mesh* mesh, const Face* faces, size_t count);

private:

    /**
     * @brief Polygon data in face order.
     */
    std::vector<Face> faces_;

    /**
     * @brief Borders.
     */
    Base::FlatSet<Halfedge> borders_;
};

}

#endif
