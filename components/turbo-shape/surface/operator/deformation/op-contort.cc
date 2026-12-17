/**
 * @file op-contort.cc
 * @brief Twists a surface about a directed coordinate axis with absolute drag weights.
 */

#include "op.h"

#include "op-contort-context.h"
#include "position-edit.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Evaluates the original axial twist against immutable starting positions.
 * @param context Optional interactive edit bound to the same active surface.
 * @param dir Signed model-space coordinate direction.
 * @param angle Rotation at the positive endpoint in degrees.
 * @return False if the axis has no span or the resulting surface is invalid.
 */
bool OP::Contort(
    std::shared_ptr<OPContortContext> context,
    Math3D::CoordinateDir             dir,
    float                             angle) {
    if (!mesh_ || !std::isfinite(angle) || (context && context->related_mesh_ != mesh_)) {
        return false;
    }
    const auto box = Bounds(*mesh_);
    if (box.Empty()) {
        return false;
    }

    /*
     * Match the original normalization and operation order. The positive and
     * negative endpoints receive equal rotations with opposite signs.
     */
    const auto axis    = Math3D::DirVector(dir);
    const auto index   = axis.x != 0 ? 0 : axis.y != 0 ? 1 : 2;
    auto       end     = box.GetCenter();
    end[index]         = axis[index] > 0 ? box.GetMax()[index] : box.GetMin()[index];
    const float span   = box.GetExtents()[index];
    const float length = std::sqrt(span * span);
    if (Base::IsZero(length) || !std::isfinite(length)) {
        return false;
    }

    std::vector<OPContortContext::V> changes;
    if (context) {
        changes.resize(mesh_->VerticesSize());
    }
    const auto candidate = Detail::MapPositions(*mesh_, [&](Vertex v, const glm::vec3& p) {
        const float weight = static_cast<float>(1.0 - 2 * (glm::dot(axis, end - p) / length));
        if (context) {
            changes[v.Index()] = {v, p, weight};
        }
        if (Base::IsZero(angle)) {
            return p;
        }
        const auto rotation = glm::rotate(glm::mat4(1), glm::radians(angle) * weight, axis);
        return Math::Transform(rotation, p, true);
    });
    if (!candidate || !mesh_->TryCommitPositions(*candidate)) {
        return false;
    }
    if (context) {
        context->axis_of_rotation_ = axis;
        context->rotate_angle_     = angle;
        context->vs_               = std::move(changes);
        context->version_          = candidate;
    }
    return true;
}

}
