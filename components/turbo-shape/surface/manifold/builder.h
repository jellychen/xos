/**
 * @file builder.h
 * @brief Builder for halfedge mesh.
 */

#ifndef TS_SURFACE_MANIFOLD_BUILDER_H
#define TS_SURFACE_MANIFOLD_BUILDER_H

#include "base/require.h"
#include "base/containers/noncopyable-nonheap.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::Manifold {

/**
 * @brief Builder for halfedge connectivity.
 */
class Builder final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the builder from the supplied parameters.
     * @param mesh Surface mesh borrowed for the operation.
     */
    explicit Builder(Mesh* mesh);

    /**
     * @brief Releases the resources held by this builder.
     */
    virtual ~Builder();

    /**
     * @brief Starts collecting face loops and recording duplicated vertices.
     */
    void BeginSurface();

    /**
     * @brief Appends a vertex at the supplied position.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     * @return Handle of the requested vertex.
     */
    Vertex AddVertex(float x, float y, float z);

    /**
     * @brief Appends a vertex at the supplied position.
     * @param p Vector in the active coordinate frame.
     * @return Handle of the requested vertex.
     */
    Vertex AddVertex(const vec3& p);

    /**
     * @brief Appends one triangle with the given winding.
     * @param v1 Second corner in boundary order.
     * @param v2 Third corner in boundary order.
     * @param v3 Fourth corner in boundary order.
     * @return Handle of the requested face.
     */
    Face AddTriangle(Vertex v1, Vertex v2, Vertex v3);

    /**
     * @brief Appends one quadrilateral with the given winding.
     * @param v1 Second corner in boundary order.
     * @param v2 Third corner in boundary order.
     * @param v3 Fourth corner in boundary order.
     * @param v4 Vertex used for this operation.
     * @return Handle of the requested face.
     */
    Face AddQuad(Vertex v1, Vertex v2, Vertex v3, Vertex v4);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param vertices Vertex data in traversal order.
     * @return Handle of the requested face.
     */
    Face AddFace(const std::vector<Vertex>& vertices);

    /**
     * @brief Resolves nonmanifold vertex fans and removes isolated input vertices.
     * @param needGarbageCollection Flag controlling need garbage collection.
     */
    void EndSurface(bool needGarbageCollection = false);

    /**
     * @brief Retrieves the face vertices of the builder.
     * @return Borrowed face vertices reference, valid while the underlying storage is unchanged.
     */
    const std::vector<Vertex>& FaceVertices() const {
        return face_vertices_;
    }

private:

    /**
     * @brief Checks the corner count, index range and uniqueness of a face loop.
     * @param vertices Vertex data in traversal order.
     * @return True if the requested operation succeeds.
     */
    bool VerticesValid(const std::vector<Vertex>& vertices);

    /**
     * @brief Copies the vertex.
     * @param v Vertex handle in the active mesh.
     * @return Copy vertex.
     */
    Vertex CopyVertex(Vertex v);

    /**
     * @brief Resolves an input vertex to the current manifold copy.
     * @param v Vertex handle in the active mesh.
     * @return Mapped vertex.
     */
    Vertex MappedVertex(Vertex v);

    /**
     * @brief Resolves the non manifold vertices.
     * @param mesh Surface mesh borrowed for the operation.
     * @return Resolve non manifold vertices.
     */
    std::size_t ResolveNonManifoldVertices(Mesh* mesh);

    typedef std::unordered_map<Vertex, std::vector<Vertex>, Vertex::Hash> CopyRecord;

    /**
     * @brief Resolves the non manifold vertex.
     * @param h Halfedge handle in the active mesh.
     * @param mesh Surface mesh borrowed for the operation.
     * @param copyRecord Copy record.
     * @return Resolve non manifold vertex.
     */
    std::size_t ResolveNonManifoldVertex(Halfedge h, Mesh* mesh, CopyRecord& copyRecord);

    /**
     * @brief Surface mesh used by the current operation.
     */
    Mesh* mesh_ = nullptr;

    /**
     * @brief Number of faces less three vertices.
     */
    std::size_t num_faces_less_three_vertices_ = 0;

    /**
     * @brief Number of faces duplicate vertices.
     */
    std::size_t num_faces_duplicate_vertices_;

    /**
     * @brief Number of faces out of range vertices.
     */
    std::size_t num_faces_out_of_range_vertices_;

    /**
     * @brief Number of faces unknown topology.
     */
    std::size_t num_faces_unknown_topology_;

    /**
     * @brief Copied vertices for linking.
     */
    CopyRecord copied_vertices_for_linking_;

    /**
     * @brief Copied vertices.
     */
    CopyRecord copied_vertices_;

    /**
     * @brief Face vertices in storage order.
     */
    std::vector<Vertex> face_vertices_;

    /**
     * @brief Original vertex.
     */
    VertexProperty<Vertex> original_vertex_;

    /**
     * @brief Outgoing halfedges in storage order.
     */
    std::unordered_map<int, std::vector<int>> outgoing_halfedges_;
};

}

#endif
