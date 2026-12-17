/**
 * @file op-taper.cc
 * @brief Applies the signed axial taper while retaining the original displacement field.
 */

#include "op.h"

#include "op-taper-context.h"
#include "position-edit.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Tapers a checked surface toward one end of its bounding box.
 * @param context Optional interactive edit bound to this mesh.
 * @param dir Axis and sign selecting the end of maximum contraction.
 * @param percent Fraction of the displacement, clamped to the unit interval.
 * @return False for an invalid axis span or collapsed candidate.
 */
bool OP::Taper(std::shared_ptr<OPTaperContext> context, Math3D::CoordinateDir dir, float percent) {
    if (!mesh_ || !std::isfinite(percent) || (context && context->related_mesh_ != mesh_)) {
        return false;
    }
    const auto box = Bounds(*mesh_);
    if (box.Empty()) {
        return false;
    }

    /*
     * Only the chosen coordinate differs at the two ends of the centerline.
     * Keep the axial projection and division order used by the edit context.
     */
    const auto axis  = Math3D::DirVector(dir);
    const auto index = axis.x != 0 ? 0 : axis.y != 0 ? 1 : 2;
    auto       start = box.GetCenter(), end = start;
    start[index]       = axis[index] > 0 ? box.GetMax()[index] : box.GetMin()[index];
    end[index]         = axis[index] > 0 ? box.GetMin()[index] : box.GetMax()[index];
    const auto  span   = end - start;
    const float length = glm::length(span);
    if (Base::IsZero(length) || !std::isfinite(length)) {
        return false;
    }
    const auto direction = span / length;
    percent              = std::clamp(percent, 0.0f, 1.0f);
    std::vector<OPTaperContext::V> changes;
    if (context) {
        changes.resize(mesh_->VerticesSize());
    }
    const auto candidate = Detail::MapPositions(*mesh_, [&](Vertex v, const glm::vec3& p) {
        const auto  delta    = p - start;
        const float distance = glm::dot(delta, direction);
        const auto  displacement =
            distance < 0 || Base::IsZero(distance)
                 ? -delta
                 : (span * distance / length - delta) * (length - distance) / length;
        if (context) {
            changes[v.Index()] = {v, p, displacement};
        }
        return Base::IsZero(percent) ? p : p + displacement * percent;
    });
    if (!candidate || !mesh_->TryCommitPositions(*candidate)) {
        return false;
    }
    if (context) {
        context->percent_offset_ = percent;
        context->vs_             = std::move(changes);
        context->version_        = candidate;
    }
    return true;
}

}
