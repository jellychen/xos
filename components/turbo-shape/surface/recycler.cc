/**
 * @file recycler.cc
 * @brief Recycler for halfedge mesh.
 */

#include "recycler.h"

namespace XOS::TS::Surface {

/**
 * @brief Transfers the recycler state from another instance.
 * @param other Instance whose contents can be moved.
 */
Recycler::Recycler(Recycler&& other) {
    operator=(std::move(other));
}

/**
 * @brief Replaces the current state by moving from the source instance.
 * @param other Source instance whose state is moved.
 * @return Reference to the updated instance.
 */
Recycler& Recycler::operator=(Recycler&& other) {
    vertices_ = std::move(other.vertices_);
    edges_    = std::move(other.edges_);
    faces_    = std::move(other.faces_);
    return *this;
}

/**
 * @brief Checks for vertices.
 * @return True if vertices is available.
 */
bool Recycler::HasVertices() const {
    return !vertices_.empty();
}

/**
 * @brief Checks for edges.
 * @return True if edges is available.
 */
bool Recycler::HasEdges() const {
    return !edges_.empty();
}

/**
 * @brief Checks for faces.
 * @return True if faces is available.
 */
bool Recycler::HasFaces() const {
    return !faces_.empty();
}

/**
 * @brief Appends a vertex at the supplied position.
 * @param vertex Vertex handle in the active mesh.
 */
void Recycler::AddVertex(const Vertex& vertex) {
    if (vertex.IsValid()) {
        vertices_.emplace(vertex);
    }
}

/**
 * @brief Adds a connection between the specified endpoints.
 * @param edge Edge to process.
 */
void Recycler::AddEdge(const Edge& edge) {
    if (edge.IsValid()) {
        edges_.emplace(edge);
    }
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param face Face to process.
 */
void Recycler::AddFace(const Face& face) {
    if (face.IsValid()) {
        faces_.emplace(face);
    }
}

/**
 * @brief Acquires the vertex.
 * @return Obtain vertex.
 */
Vertex Recycler::ObtainVertex() {
    if (vertices_.empty()) {
        return {};
    }
    auto v = vertices_.top();
    vertices_.pop();
    return v;
}

/**
 * @brief Acquires the edge.
 * @return Obtain edge.
 */
Edge Recycler::ObtainEdge() {
    if (edges_.empty()) {
        return {};
    }
    auto e = edges_.top();
    edges_.pop();
    return e;
}

/**
 * @brief Acquires the face.
 * @return Obtain face.
 */
Face Recycler::ObtainFace() {
    if (faces_.empty()) {
        return {};
    }
    auto f = faces_.top();
    faces_.pop();
    return f;
}

/**
 * @brief Discards all reusable handles after compaction or a change of mesh version.
 */
void Recycler::Clear() {
    while (!vertices_.empty()) {
        vertices_.pop();
    }
    while (!edges_.empty()) {
        edges_.pop();
    }
    while (!faces_.empty()) {
        faces_.pop();
    }
}

}
