/**
 * @file mesh-halfedge-accessor.h
 * @brief Mesh halfedge accessor for halfedge mesh.
 */

#ifndef TS_SURFACE_MESH_HALFEDGE_ACCESSOR_H
#define TS_SURFACE_MESH_HALFEDGE_ACCESSOR_H

#include "base/require.h"
#include "base/containers/nonheap.h"
#include "mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Mesh halfedge accessor for halfedge connectivity.
 */
class MeshHalfedgeAccessor final : public XOS::TS::Base::Nonheap {
public:

    /**
     * @brief Initializes the mesh halfedge accessor from the supplied parameters.
     * @param mesh Surface mesh borrowed for the operation.
     * @param h Halfedge handle in the active mesh.
     */
    MeshHalfedgeAccessor(Mesh* mesh, const Halfedge h = {});

    /**
     * @brief Stores the supplied mesh halfedge accessor value.
     * @param h Halfedge handle in the active mesh.
     */
    void Set(const Halfedge h);

    /**
     * @brief Retrieves the requested mesh halfedge accessor value.
     * @return Borrowed get reference, valid while the underlying storage is unchanged.
     */
    const Halfedge& Get() const;

    /**
     * @brief Retrieves the assert ok of the mesh halfedge accessor.
     * @return Borrowed assert ok reference, valid while the underlying storage is unchanged.
     */
    MeshHalfedgeAccessor& AssertOk();

    /**
     * @brief Starts the current mesh halfedge accessor operation.
     * @param h Halfedge handle in the active mesh.
     * @return Initial control point in curve order.
     */
    MeshHalfedgeAccessor& Start(const Halfedge h);

    /**
     * @brief Advances the traversal to its next element.
     * @return Adjacent element in traversal order.
     */
    MeshHalfedgeAccessor& Next();

    /**
     * @brief Advances the traversal to its next element.
     * @param count Number of entries to process.
     * @return Adjacent element in traversal order.
     */
    MeshHalfedgeAccessor& Next(size_t count);

    /**
     * @brief Returns the preceding entry in traversal order.
     * @return Adjacent element in traversal order.
     */
    MeshHalfedgeAccessor& Prev();

    /**
     * @brief Returns the preceding entry in traversal order.
     * @param count Number of entries to process.
     * @return Adjacent element in traversal order.
     */
    MeshHalfedgeAccessor& Prev(size_t count);

    /**
     * @brief Retrieves the opposite of the mesh halfedge accessor.
     * @return Borrowed opposite reference, valid while the underlying storage is unchanged.
     */
    MeshHalfedgeAccessor& Opposite();

    /**
     * @brief Retrieves the target of the mesh halfedge accessor.
     * @return Target.
     */
    Vertex Target() const;

    /**
     * @brief Retrieves the target position of the mesh halfedge accessor.
     * @return Borrowed target position reference, valid while the underlying storage is unchanged.
     */
    const Point& TargetPosition() const;

    /**
     * @brief Retrieves the source of the mesh halfedge accessor.
     * @return Source.
     */
    Vertex Source() const;

    /**
     * @brief Retrieves the source position of the mesh halfedge accessor.
     * @return Borrowed source position reference, valid while the underlying storage is unchanged.
     */
    const Point& SourcePosition() const;

    /**
     * @brief Accesses the contiguous element storage.
     * @return Computed halfedge.
     */
    Halfedge Data() const;

    /**
     * @brief Retrieves the edge.
     * @return Handle of the requested edge.
     */
    Edge GetEdge() const;

    /**
     * @brief Retrieves the face.
     * @return Handle of the requested face.
     */
    Face GetFace() const;

    /**
     * @brief Computes the direction of the current geometry.
     * @return Computed vec3.
     */
    glm::vec3 Dir() const;

    /**
     * @brief Retrieves the normalize dir of the mesh halfedge accessor.
     * @return Normalize dir.
     */
    glm::vec3 NormalizeDir() const;

private:

    /**
     * @brief Surface mesh used by the current operation.
     */
    Mesh* mesh_ = nullptr;

    /**
     * @brief Directed edge associated with this record.
     */
    Halfedge halfedge_;
};

}

#endif
