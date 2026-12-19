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
    if (!mesh_ || !context || context->related_mesh_ != mesh_ ||
        !std::isfinite(glm::length(pivot))) {
        return false;
    }

    /*
     * Prepare all directions before replacing an active drag. A point at
     * the pivot remains stationary because it has no radial direction.
     */
    std::vector<OPExpandAndShrinkContext::V> entries;
    entries.reserve(mesh_->VerticesCount());
    for (const auto vertex : mesh_->Vertices()) {
        const auto point = ToGLM(mesh_->GetPosition(vertex));
        if (Math::Equals(point, pivot)) {
            continue;
        }
        const auto direction = point - pivot;
        entries.push_back({vertex, point, uniform ? glm::normalize(direction) : direction});
    }
    if (entries.empty()) {
        return false;
    }
    context->vs_     = std::move(entries);
    context->offset_ = 0;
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
    if (!mesh_ || !context || context->related_mesh_ != mesh_ || !mesh_->Available(vertex) ||
        !std::isfinite(glm::length(pivot))) {
        return false;
    }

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
    if (context->offset_ != 0) {
        context->vs_.clear();
        context->offset_ = 0;
    }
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
    if (!mesh_ || !context || context->related_mesh_ != mesh_ || !vertices || count < 2) {
        return false;
    }

    /*
     * Retain the input order for the centroid and keep the old drag alive
     * until every new handle and coordinate has been validated.
     */
    std::vector<OPExpandAndShrinkContext::V> entries;
    entries.reserve(count);
    glm::vec3 target(0);
    for (size_t i = 0; i < count; ++i) {
        if (!mesh_->Available(vertices[i])) {
            return false;
        }
        auto& entry   = entries.emplace_back();
        entry.vertex_ = vertices[i];
        entry.start_  = ToGLM(mesh_->GetPosition(vertices[i]));
        target += entry.start_;
    }
    target /= static_cast<float>(count);
    if (!std::isfinite(glm::length(target))) {
        return false;
    }
    for (auto& entry : entries) {
        entry.dir_ = target - entry.start_;
    }

    context->vs_     = std::move(entries);
    context->offset_ = 0;
    return true;
}

}
