/**
 * @file recycler.h
 * @brief Recycler for halfedge mesh.
 */

#ifndef TS_SURFACE_RECYCLER_H
#define TS_SURFACE_RECYCLER_H

#include "base/require.h"
#include "mesh-property.h"

namespace XOS::TS::Surface {

/**
 * @brief Recycler for halfedge connectivity.
 */
class Recycler final {
public:

    /**
     * @brief Initializes the recycler with its default state.
     */
    Recycler() = default;

    /**
     * @brief Constructs the recycler from an existing instance.
     * @param other Instance to copy or compare.
     */
    Recycler(const Recycler& other) = delete;

    /**
     * @brief Transfers the recycler state from another instance.
     * @param other Instance whose contents can be moved.
     */
    Recycler(Recycler&& other);

    /**
     * @brief Assigns the supplied state to this instance.
     * @param other Source instance to copy.
     * @return Reference to the updated instance.
     */
    Recycler& operator=(const Recycler& other) = delete;

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    Recycler& operator=(Recycler&& other);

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

    /**
     * @brief Discards the current contents.
     */
    void Clear();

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
