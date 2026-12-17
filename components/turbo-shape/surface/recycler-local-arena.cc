/**
 * @file recycler-local-arena.cc
 * @brief Recycler local arena for halfedge mesh.
 */

#include "recycler-local-arena.h"

namespace XOS::TS::Surface {

inline namespace {
thread_local static RecyclerLocalArena localRecycler;

}

/**
 * @brief Initializes the recycler local arena with its default state.
 */
RecyclerLocalArena::RecyclerLocalArena() {
}

/**
 * @brief Retrieves the instance.
 * @return Borrowed instance reference, valid while the underlying storage is unchanged.
 */
RecyclerLocalArena& RecyclerLocalArena::GetInstance() {
    return localRecycler;
}

/**
 * @brief Updates the recycler.
 * @param recycler Recycler.
 */
void RecyclerLocalArena::SetRecycler(Recycler* recycler) {
    recycler_ = recycler;
}

/**
 * @brief Retrieves the recycler.
 * @return Borrowed pointer to the recycler, valid while its owner retains the storage.
 */
Recycler* RecyclerLocalArena::GetRecycler() const {
    return recycler_;
}

/**
 * @brief Checks for vertices.
 * @return True if vertices is available.
 */
bool RecyclerLocalArena::HasVertices() const {
    if (recycler_) {
        return recycler_->HasVertices();
    }

    return false;
}

/**
 * @brief Checks for edges.
 * @return True if edges is available.
 */
bool RecyclerLocalArena::HasEdges() const {
    if (recycler_) {
        return recycler_->HasEdges();
    }

    return false;
}

/**
 * @brief Checks for faces.
 * @return True if faces is available.
 */
bool RecyclerLocalArena::HasFaces() const {
    if (recycler_) {
        return recycler_->HasFaces();
    }

    return false;
}

/**
 * @brief Appends a vertex at the supplied position.
 * @param vertex Vertex handle in the active mesh.
 */
void RecyclerLocalArena::AddVertex(const Vertex& vertex) {
    if (vertex.IsValid() && recycler_) {
        recycler_->AddVertex(vertex);
    }
}

/**
 * @brief Adds a connection between the specified endpoints.
 * @param edge Edge to process.
 */
void RecyclerLocalArena::AddEdge(const Edge& edge) {
    if (edge.IsValid() && recycler_) {
        recycler_->AddEdge(edge);
    }
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param face Face to process.
 */
void RecyclerLocalArena::AddFace(const Face& face) {
    if (face.IsValid() && recycler_) {
        recycler_->AddFace(face);
    }
}

/**
 * @brief Acquires the vertex.
 * @return Obtain vertex.
 */
Vertex RecyclerLocalArena::ObtainVertex() {
    if (recycler_) {
        return recycler_->ObtainVertex();
    }

    return {};
}

/**
 * @brief Acquires the edge.
 * @return Obtain edge.
 */
Edge RecyclerLocalArena::ObtainEdge() {
    if (recycler_) {
        return recycler_->ObtainEdge();
    }

    return {};
}

/**
 * @brief Acquires the face.
 * @return Obtain face.
 */
Face RecyclerLocalArena::ObtainFace() {
    if (recycler_) {
        return recycler_->ObtainFace();
    }

    return {};
}

}
