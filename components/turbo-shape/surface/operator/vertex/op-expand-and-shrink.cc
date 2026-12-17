/**
 * @file op-expand-and-shrink.cc
 * @brief Op expand and shrink for halfedge mesh.
 */

#include "op.h"

#include "op-expand-and-shrink-context.h"

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief Expands the and shrink.
 * @param pivot Pivot.
 * @param context Shared operation expand and shrink context handle.
 * @param uniform Flag controlling uniform.
 * @return True if the requested operation succeeds.
 */
bool OP::ExpandAndShrink(
    const glm::vec3&                          pivot,
    std::shared_ptr<OPExpandAndShrinkContext> context,
    bool                                      uniform) {
    assert(mesh_);

    for (auto v : mesh_->Vertices()) {
        /*
         * Expand and shrink the vertex.
         */
        ExpandAndShrink(v, pivot, context, uniform);
    }

    return true;
}

/**
 * @brief Expands the and shrink.
 * @param vertex Vertex handle in the active mesh.
 * @param pivot Pivot.
 * @param context Shared operation expand and shrink context handle.
 * @param uniform Flag controlling uniform.
 * @return True if the requested operation succeeds.
 */
bool OP::ExpandAndShrink(
    const Vertex                              vertex,
    const glm::vec3&                          pivot,
    std::shared_ptr<OPExpandAndShrinkContext> context,
    bool                                      uniform) {
    assert(mesh_);

    /*
     * Check if the vertex is valid.
     */
    if (!mesh_ || !mesh_->IsValid(vertex) || mesh_->IsDeleted(vertex)) {
        return false;
    }

    /*
     * Create a vertex.
     */
    OPExpandAndShrinkContext::V v;
    v.vertex_ = vertex;

    /*
     * Get the position of the vertex.
     */
    v.start_ = ToGLM(mesh_->GetPosition(vertex));

    if (XOS::TS::Math::Equals(v.start_, pivot)) {
        return false;
    }

    /*
     * Calculate the direction of the vertex.
     */
    v.dir_ = v.start_ - pivot;

    if (uniform) {
        /*
         * Normalize the direction.
         */
        v.dir_ = glm::normalize(v.dir_);
    }

    /*
     * Add the vertex to the context.
     */
    context->vs_.emplace_back(v);

    return true;
}

/**
 * @brief Expands the and shrink.
 * @param vertices Vertex data in traversal order.
 * @param count Number of entries to process.
 * @param context Shared operation expand and shrink context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::ExpandAndShrink(
    const Vertex*                             vertices,
    size_t                                    count,
    std::shared_ptr<OPExpandAndShrinkContext> context) {
    assert(mesh_);

    if (!mesh_ || !context || nullptr == vertices || count == 0) {
        return false;
    }

    /*
     * Compute the target position.
     */
    glm::vec3 target = {0, 0, 0};
    size_t    size   = 0;
    for (size_t i = 0; i < count; ++i) {
        const auto& vertex = vertices[i];

        /*
         * Skip invalid vertices.
         */
        if (!mesh_->IsValid(vertex) || mesh_->IsDeleted(vertex)) {
            continue;
        }
        target += ToGLM(mesh_->GetPosition(vertex));
        size++;
    }

    if (size < 2) {
        return false;
    }

    /*
     * Compute the average position.
     */
    target = target / (float)size;

    /*
     * Compute the direction from the average position to each vertex.
     */
    for (size_t i = 0; i < count; ++i) {
        const auto& vertex = vertices[i];

        /*
         * Skip invalid vertices.
         */
        if (!mesh_->IsValid(vertex) || mesh_->IsDeleted(vertex)) {
            continue;
        }

        context->vs_.emplace_back();
        auto& ref   = context->vs_.back();
        ref.vertex_ = vertex;
        ref.start_  = ToGLM(mesh_->GetPosition(vertex));
        ref.dir_    = target - ref.start_;
    }

    return true;
}

}
