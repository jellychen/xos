/**
 * @file op-cubization.cc
 * @brief Op cubization for halfedge mesh.
 */

#include "op.h"

#include "op-cubization-context.h"
#include "position-edit.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Applies the cubization operation to the current selection.
 * @param percent Relative amount as a fraction of the reference value.
 * @param context Shared operation cubization context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::Cubization(float percent, std::shared_ptr<OPCubizationContext> context) {
    if (!mesh_ || !mesh_->VerticesCount()) {
        return false;
    }
    const auto box = Bounds(*mesh_);
    return Cubization(percent, box, context);
}

/**
 * @brief Applies the cubization operation to the current selection.
 * @param percent Relative amount as a fraction of the reference value.
 * @param box Axis-aligned bounds.
 * @param context Shared operation cubization context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::Cubization(
    float                                percent,
    const XOS::TS::Math3D::AABB::Box&    box,
    std::shared_ptr<OPCubizationContext> context) {
    if (!mesh_ || !std::isfinite(percent) || (context && context->related_mesh_ != mesh_) ||
        box.Empty()) {
        return false;
    }

    const auto center = box.GetCenter();
    const auto lower  = box.GetMin() - center;
    const auto upper  = box.GetMax() - center;
    percent           = std::clamp(percent, 0.0f, 1.0f);
    std::vector<OPCubizationContext::V> changes;
    if (context) {
        changes.resize(mesh_->VerticesSize());
    }
    const bool applied = mesh_->MapPositions([&](Vertex v, const glm::vec3& p) {
        if (Math::Equals(p, center)) {
            return p;
        }
        /*
         * The ray starts inside the box. Only the plane ahead of the ray
         * on each axis can be hit. Keep the original XYZ tie order and
         * compare the rounded intersection points, including near corners.
         */
        const auto direction = glm::normalize(p - center);
        auto       target    = p;
        float      best      = std::numeric_limits<float>::max();
        for (int axis = 0; axis < 3; ++axis) {
            const auto component = direction[axis];
            if (Base::IsZero(component)) {
                continue;
            }
            const auto  extent   = component < 0 ? lower[axis] : upper[axis];
            const auto  hit      = center + (extent / component) * direction;
            const float distance = glm::distance(center, hit);
            if (distance < best) {
                best   = distance;
                target = hit;
            }
        }
        if (context) {
            changes[v.Index()] = {v, p, target};
        }
        return Base::IsZero(percent) ? p : (1 - percent) * p + percent * target;
    });
    if (!applied) {
        return false;
    }
    if (context) {
        context->percent_offset_ = percent;
        context->vs_             = std::move(changes);
        context->drag_.Bind(*mesh_, context->vs_);
    }
    return true;
}

}
