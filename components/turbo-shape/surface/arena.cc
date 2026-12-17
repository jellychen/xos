/**
 * @file arena.cc
 * @brief Arena for halfedge mesh.
 */

#include "arena.h"

namespace XOS::TS::Surface {

namespace {

static thread_local Arena* currentArena = nullptr;

}

/**
 * @brief Initializes the arena from the supplied parameters.
 * @param mesh Surface mesh borrowed for the operation.
 * @throws std::runtime_error Arena currentArena != nullptr.
 * @throws std::invalid_argument Arena mesh is invalid.
 */
Arena::Arena(Mesh* mesh) : mesh_(mesh) {
    if (currentArena) {
        throw std::runtime_error("Arena currentArena != nullptr");
    }

    if (!mesh_) {
        throw std::invalid_argument("Arena mesh is invalid");
    }

    currentArena = this;
}

/**
 * @brief Releases the resources held by this arena.
 */
Arena::~Arena() {
    assert(mesh_);

    while (!vertices_.empty()) {
        auto v = vertices_.top();
        vertices_.pop();
        mesh_->DeleteVertexUnchecked(v);
    }

    while (!edges_.empty()) {
        auto e = edges_.top();
        edges_.pop();
        mesh_->DeleteEdgeUnchecked(e);
    }

    while (!faces_.empty()) {
        auto f = faces_.top();
        faces_.pop();
        mesh_->DeleteFaceUnchecked(f);
    }

    currentArena = nullptr;
}

/**
 * @brief Retrieves the instance.
 * @return Borrowed pointer to the instance, valid while its owner retains the storage.
 */
Arena* Arena::GetInstance() {
    return currentArena;
}

/**
 * @brief Acquires the vertex.
 * @return Obtain vertex.
 */
Vertex Arena::ObtainVertex() {
    assert(mesh_);
    if (!vertices_.empty()) {
        auto v = vertices_.top();
        vertices_.pop();
        return v;
    }

    return mesh_->NewVertex();
}

/**
 * @brief Acquires the edge.
 * @return Obtain edge.
 */
Halfedge Arena::ObtainEdge() {
    assert(mesh_);
    if (!edges_.empty()) {
        auto e = edges_.top();
        edges_.pop();
        return mesh_->GetHalfedge(e, 0);
    }

    return mesh_->NewEdge();
}

/**
 * @brief Acquires the face.
 * @return Obtain face.
 */
Face Arena::ObtainFace() {
    assert(mesh_);
    if (!faces_.empty()) {
        auto f = faces_.top();
        faces_.pop();
        return f;
    }

    return mesh_->NewFace();
}

/**
 * @brief Makes the released element available for reuse.
 * @param vertex Vertex handle in the active mesh.
 */
void Arena::Recycle(const Vertex& vertex) {
    vertices_.emplace(vertex);
}

/**
 * @brief Makes the released element available for reuse.
 * @param edge Edge to process.
 */
void Arena::Recycle(const Edge& edge) {
    edges_.emplace(edge);
}

/**
 * @brief Makes the released element available for reuse.
 * @param face Face to process.
 */
void Arena::Recycle(const Face& face) {
    faces_.emplace(face);
}

}
