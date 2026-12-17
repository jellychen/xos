/**
 * @file arena.h
 * @brief Arena for halfedge mesh.
 */

#ifndef TS_SURFACE_ARENA_H
#define TS_SURFACE_ARENA_H

#include "base/require.h"
#include "base/containers/noncopyable-nonheap.h"
#include "mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Arena for halfedge connectivity.
 */
class Arena final : public XOS::TS::Base::NoncopyableNonheap {
public:

    /**
     * @brief Initializes the arena from the supplied parameters.
     * @param mesh Surface mesh borrowed for the operation.
     */
    Arena(Mesh* mesh);

    /**
     * @brief Releases the resources held by this arena.
     */
    ~Arena();

    /**
     * @brief Retrieves the instance.
     * @return Borrowed pointer to the instance, valid while its owner retains the storage.
     */
    static Arena* GetInstance();

    /**
     * @brief Acquires the vertex.
     * @return Obtain vertex.
     */
    Vertex ObtainVertex();

    /**
     * @brief Acquires the edge.
     * @return Obtain edge.
     */
    Halfedge ObtainEdge();

    /**
     * @brief Acquires the face.
     * @return Obtain face.
     */
    Face ObtainFace();

    /**
     * @brief Makes the released element available for reuse.
     * @param vertex Vertex handle in the active mesh.
     */
    void Recycle(const Vertex& vertex);

    /**
     * @brief Makes the released element available for reuse.
     * @param edge Edge to process.
     */
    void Recycle(const Edge& edge);

    /**
     * @brief Makes the released element available for reuse.
     * @param face Face to process.
     */
    void Recycle(const Face& face);

private:

    /**
     * @brief Surface mesh used by the current operation.
     */
    Mesh* mesh_ = nullptr;

    /**
     * @brief Vertex data in storage order.
     */
    std::stack<Vertex> vertices_;

    /**
     * @brief Edges in storage order.
     */
    std::stack<Edge> edges_;

    /**
     * @brief Polygon data in face order.
     */
    std::stack<Face> faces_;
};

}

#endif
