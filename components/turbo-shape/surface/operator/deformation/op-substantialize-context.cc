/**
 * @file op-substantialize-context.cc
 * @brief Op substantialize context for halfedge mesh.
 */

#include "op-substantialize-context.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation substantialize
 * context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPSubstantializeContext::OPSubstantializeContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Adds the front vertex.
 * @param v Vertex handle in the active mesh.
 * @param start Initial position or index.
 * @param normal Normal direction in model space.
 */
void OPSubstantializeContext::AddFrontVertex(
    const Vertex&    v,
    const glm::vec3& start,
    const glm::vec3& normal) {
    front_vertices_.emplace_back();
    auto& ref   = front_vertices_.back();
    ref.vertex_ = v;
    ref.start_  = start;
    ref.normal_ = normal;
}

/**
 * @brief Adds the back vertex.
 * @param v Vertex handle in the active mesh.
 * @param start Initial position or index.
 * @param normal Normal direction in model space.
 */
void OPSubstantializeContext::AddBackVertex(
    const Vertex&    v,
    const glm::vec3& start,
    const glm::vec3& normal) {
    back_vertices_.emplace_back();
    auto& ref   = back_vertices_.back();
    ref.vertex_ = v;
    ref.start_  = start;
    ref.normal_ = normal;
}

/**
 * @brief Checks whether the operation substantialize context contains no elements.
 * @return True when the active range is empty.
 */
bool OPSubstantializeContext::Empty() const {
    return front_vertices_.empty() && back_vertices_.empty();
}

/**
 * @brief Updates the front vertices offset.
 * @param offset Displacement or starting offset.
 */
void OPSubstantializeContext::SetFrontVerticesOffset(float offset) {
    assert(related_mesh_);
    offset = std::max(0.0f, offset);
    if (XOS::TS::Base::Equal(front_offset_, offset)) {
        return;
    } else {
        front_offset_ = offset;
    }

    for (auto& v : front_vertices_) {
        const auto p = v.start_ + front_offset_ * v.normal_;
        related_mesh_->SetPosition(v.vertex_, Point(p.x, p.y, p.z));
    }
}

/**
 * @brief Updates the back vertices offset.
 * @param offset Displacement or starting offset.
 */
void OPSubstantializeContext::SetBackVerticesOffset(float offset) {
    assert(related_mesh_);
    offset = std::max(0.0f, offset);
    if (XOS::TS::Base::Equal(back_offset_, offset)) {
        return;
    } else {
        back_offset_ = offset;
    }

    /*
     * Set the offset for all back vertices.
     */
    for (auto& v : back_vertices_) {
        const auto p = v.start_ + back_offset_ * v.normal_;
        related_mesh_->SetPosition(v.vertex_, Point(p.x, p.y, p.z));
    }
}

}
