/**
 * @file op-sphericize.cc
 * @brief Op sphericize for halfedge mesh.
 */

#include "op.h"

#include "op-sphericize-context.h"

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

    /*
     * Capture both the edit and its drag parameters privately. A failed
     * candidate must not replace the previous slider state or mesh version.
     */
    percent                                       = std::clamp(percent, 0.0f, 1.0f);
    auto                                candidate = mesh_->MakeSnapshot();
    std::vector<OPSphericizeContext::V> changes;
    if (context) {
        changes.reserve(mesh_->VerticesCount());
    }

    for (auto v : mesh_->Vertices()) {
        const auto& position = mesh_->GetPosition(v);

        glm::vec3 p = {position[0], position[1], position[2]};

        if (XOS::TS::Math::Equals(p, center)) {
            continue;
        }

        glm::vec3 intersectPosition;
        glm::vec3 intersectNormal;

        if (!glm::intersectRaySphere(
                center,
                glm::normalize(p - center),
                center,
                r,
                intersectPosition,
                intersectNormal)) {
            continue;
        }

        if (context) {
            OPSphericizeContext::V change;
            change.vertex_ = v;

            change.start_ = p;

            change.target_ = intersectPosition;

            changes.emplace_back(change);
        }

        if (!XOS::TS::Base::IsZero(percent)) {
            p = (1 - percent) * p + percent * intersectPosition;

            candidate->SetPosition(v, Point(p.x, p.y, p.z));
        }
    }

    if (!mesh_->TryCommitPositions(*candidate)) {
        return false;
    }
    if (context) {
        context->percent_offset_ = percent;
        context->vs_             = std::move(changes);
        context->version_        = std::move(candidate);
    }
    return true;
}

}
