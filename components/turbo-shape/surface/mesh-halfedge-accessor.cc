/**
 * @file mesh-halfedge-accessor.cc
 * @brief Mesh halfedge accessor for halfedge mesh.
 */

#include "mesh-halfedge-accessor.h"

namespace XOS::TS::Surface {

/**
 * @brief Initializes the mesh halfedge accessor from the supplied parameters.
 * @param mesh Surface mesh borrowed for the operation.
 * @param h Halfedge handle in the active mesh.
 * @throws std::invalid_argument Mesh can not be nullptr.
 */
MeshHalfedgeAccessor::MeshHalfedgeAccessor(Mesh* mesh, const Halfedge h)
    : mesh_(mesh), halfedge_(h) {
    if (nullptr == mesh_) {
        throw std::invalid_argument("mesh can not be nullptr");
    }
}

/**
 * @brief Stores the supplied mesh halfedge accessor value.
 * @param h Halfedge handle in the active mesh.
 */
void MeshHalfedgeAccessor::Set(const Halfedge h) {
    halfedge_ = h;
}

/**
 * @brief Retrieves the requested mesh halfedge accessor value.
 * @return Borrowed get reference, valid while the underlying storage is unchanged.
 */
const Halfedge& MeshHalfedgeAccessor::Get() const {
    return halfedge_;
}

/**
 * @brief Retrieves the assert ok of the mesh halfedge accessor.
 * @return Borrowed assert ok reference, valid while the underlying storage is unchanged.
 * @throws std::runtime_error Halfedge is.
 */
MeshHalfedgeAccessor& MeshHalfedgeAccessor::AssertOk() {
    assert(mesh_);
    if (!mesh_->IsValid(halfedge_) || mesh_->IsDeleted(halfedge_)) {
        throw std::runtime_error("halfedge is ???");
    }

    return *this;
}

/**
 * @brief Starts the current mesh halfedge accessor operation.
 * @param h Halfedge handle in the active mesh.
 * @return Initial control point in curve order.
 */
MeshHalfedgeAccessor& MeshHalfedgeAccessor::Start(const Halfedge h) {
    assert(mesh_);
    halfedge_ = h;
    return *this;
}

/**
 * @brief Advances the traversal to its next element.
 * @return Adjacent element in traversal order.
 */
MeshHalfedgeAccessor& MeshHalfedgeAccessor::Next() {
    assert(mesh_);
    halfedge_ = mesh_->NextHalfedge(halfedge_);
    return *this;
}

/**
 * @brief Advances the traversal to its next element.
 * @param count Number of entries to process.
 * @return Adjacent element in traversal order.
 */
MeshHalfedgeAccessor& MeshHalfedgeAccessor::Next(size_t count) {
    for (size_t i = 0; i < count; ++i) {
        Next();
    }

    return *this;
}

/**
 * @brief Returns the preceding entry in traversal order.
 * @return Adjacent element in traversal order.
 */
MeshHalfedgeAccessor& MeshHalfedgeAccessor::Prev() {
    assert(mesh_);
    halfedge_ = mesh_->PrevHalfedge(halfedge_);
    return *this;
}

/**
 * @brief Returns the preceding entry in traversal order.
 * @param count Number of entries to process.
 * @return Adjacent element in traversal order.
 */
MeshHalfedgeAccessor& MeshHalfedgeAccessor::Prev(size_t count) {
    for (size_t i = 0; i < count; ++i) {
        Prev();
    }

    return *this;
}

/**
 * @brief Retrieves the opposite of the mesh halfedge accessor.
 * @return Borrowed opposite reference, valid while the underlying storage is unchanged.
 */
MeshHalfedgeAccessor& MeshHalfedgeAccessor::Opposite() {
    assert(mesh_);
    halfedge_ = mesh_->OppositeHalfedge(halfedge_);
    return *this;
}

/**
 * @brief Retrieves the target of the mesh halfedge accessor.
 * @return Target.
 */
Vertex MeshHalfedgeAccessor::Target() const {
    assert(mesh_);
    return mesh_->Target(halfedge_);
}

/**
 * @brief Retrieves the target position of the mesh halfedge accessor.
 * @return Borrowed target position reference, valid while the underlying storage is unchanged.
 */
const Point& MeshHalfedgeAccessor::TargetPosition() const {
    assert(mesh_);
    return mesh_->GetPosition(mesh_->Target(halfedge_));
}

/**
 * @brief Retrieves the source of the mesh halfedge accessor.
 * @return Source.
 */
Vertex MeshHalfedgeAccessor::Source() const {
    assert(mesh_);
    return mesh_->Source(halfedge_);
}

/**
 * @brief Retrieves the source position of the mesh halfedge accessor.
 * @return Borrowed source position reference, valid while the underlying storage is unchanged.
 */
const Point& MeshHalfedgeAccessor::SourcePosition() const {
    assert(mesh_);
    return mesh_->GetPosition(mesh_->Source(halfedge_));
}

/**
 * @brief Accesses the contiguous element storage.
 * @return Computed halfedge.
 */
Halfedge MeshHalfedgeAccessor::Data() const {
    return halfedge_;
}

/**
 * @brief Retrieves the edge.
 * @return Handle of the requested edge.
 */
Edge MeshHalfedgeAccessor::GetEdge() const {
    assert(mesh_);
    return mesh_->GetEdge(halfedge_);
}

/**
 * @brief Retrieves the face.
 * @return Handle of the requested face.
 */
Face MeshHalfedgeAccessor::GetFace() const {
    assert(mesh_);
    return mesh_->GetFace(halfedge_);
}

/**
 * @brief Computes the direction of the current geometry.
 * @return Computed vec3.
 */
glm::vec3 MeshHalfedgeAccessor::Dir() const {
    assert(mesh_);
    auto v0 = mesh_->Source(halfedge_);
    auto v1 = mesh_->Target(halfedge_);
    auto p0 = mesh_->GetPosition(v0);
    auto p1 = mesh_->GetPosition(v1);
    return glm::vec3(p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]);
}

/**
 * @brief Retrieves the normalize dir of the mesh halfedge accessor.
 * @return Normalize dir.
 */
glm::vec3 MeshHalfedgeAccessor::NormalizeDir() const {
    return glm::normalize(Dir());
}

}
