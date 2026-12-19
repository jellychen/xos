/**
 * @file op-sphericize.cc
 * @brief Op sphericize for halfedge mesh.
 */

#include "op.h"

#include "op-sphericize-context.h"
#include "position-edit.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Applies the sphericize operation to the current selection.
 * @param percent Relative amount as a fraction of the reference value.
 * @param context Shared operation sphericize context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::Sphericize(float percent, std::shared_ptr<OPSphericizeContext> context) {
    if (!mesh_ || !mesh_->VerticesCount()) {
        return false;
    }
    auto verticesMean = VerticesPositionAverage(*mesh_.get());

    auto r = VerticesMaxDistance(*mesh_.get(), verticesMean);

    return Sphericize(percent, ToGLM(verticesMean), r, context);
}

/**
 * @brief Applies the sphericize operation to the current selection.
 * @param percent Relative amount as a fraction of the reference value.
 * @param center Center in model coordinates.
 * @param r Radius in model units.
 * @param context Shared operation sphericize context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::Sphericize(
    float                                percent,
    const glm::vec3&                     center,
    float                                r,
    std::shared_ptr<OPSphericizeContext> context) {
    if (!mesh_ || !std::isfinite(percent) || (context && context->related_mesh_ != mesh_) ||
        !(r > 0) || !std::isfinite(r) || !std::isfinite(center.x) || !std::isfinite(center.y) ||
        !std::isfinite(center.z)) {
        return false;
    }

    percent = std::clamp(percent, 0.0f, 1.0f);
    std::vector<OPSphericizeContext::V> changes;
    if (context) {
        changes.resize(mesh_->VerticesSize());
    }
    const bool applied = mesh_->MapPositions([&](Vertex v, const glm::vec3& p) {
        if (Math::Equals(p, center)) {
            return p;
        }
        glm::vec3 target, normal;
        if (!glm::intersectRaySphere(
                center, glm::normalize(p - center), center, r, target, normal)) {
            return p;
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
