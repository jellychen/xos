/**
 * @file recycler-local-arena.h
 * @brief Recycler local arena for halfedge mesh.
 */

#ifndef TS_SURFACE_RECYCLER_LOCAL_ARENA_H
#define TS_SURFACE_RECYCLER_LOCAL_ARENA_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "mesh-property.h"
#include "recycler.h"

namespace XOS::TS::Surface {

/**
 * @brief Recycler local arena for halfedge connectivity.
 */
class RecyclerLocalArena final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the recycler local arena with its default state.
     */
    RecyclerLocalArena();

    /**
     * @brief Retrieves the instance.
     * @return Borrowed instance reference, valid while the underlying storage is unchanged.
     */
    static RecyclerLocalArena& GetInstance();

    /**
     * @brief Updates the recycler.
     * @param recycler Recycler.
     */
    void SetRecycler(Recycler* recycler);

    /**
     * @brief Retrieves the recycler.
     * @return Borrowed pointer to the recycler, valid while its owner retains the storage.
     */
    Recycler* GetRecycler() const;

    /**
     * @brief Checks for vertices.
     * @return True if vertices is available.
     */
    bool HasVertices() const;

    /**
     * @brief Checks for edges.
     * @return True if edges is available.
     */
    bool HasEdges() const;

    /**
     * @brief Checks for faces.
     * @return True if faces is available.
     */
    bool HasFaces() const;

    /**
     * @brief Appends a vertex at the supplied position.
     * @param vertex Vertex handle in the active mesh.
     */
    void AddVertex(const Vertex& vertex);

    /**
     * @brief Adds a connection between the specified endpoints.
     * @param edge Edge to process.
     */
    void AddEdge(const Edge& edge);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param face Face to process.
     */
    void AddFace(const Face& face);

    /**
     * @brief Acquires the vertex.
     * @return Obtain vertex.
     */
    Vertex ObtainVertex();

    /**
     * @brief Acquires the edge.
     * @return Obtain edge.
     */
    Edge ObtainEdge();

    /**
     * @brief Acquires the face.
     * @return Obtain face.
     */
    Face ObtainFace();

private:

    /**
     * @brief Pointer to the recycler.
     */
    Recycler* recycler_ = nullptr;
};

}

#endif
