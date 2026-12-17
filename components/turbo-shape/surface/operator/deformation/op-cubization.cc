/**
 * @file op-cubization.cc
 * @brief Op cubization for halfedge mesh.
 */

#include "op.h"

#include "op-cubization-context.h"

namespace XOS::TS::Surface::DeformationOps {

namespace {

/**
 * @brief Computes the intersection for the supplied geometry.
 * @param box Axis-aligned bounds.
 * @param ray Query ray in model coordinates.
 * @param point Point in model coordinates.
 * @return True if an intersection was found.
 */
bool Intersect(
    const XOS::TS::Math3D::AABB::Box& box,
    const XOS::TS::Math3D::Ray&       ray,
    glm::vec3&                        point) {
    bool  find     = false;
    float distance = std::numeric_limits<float>::max();

    for (int i = 0; i <= 5; ++i) {
        glm::vec3 intersectPoint = {0, 0, 0};

        if (ray.Intersect(box.GetPlane(i), &intersectPoint)) {
            find = true;

            auto d = glm::distance(ray.Origin(), intersectPoint);

            if (d < distance) {
                distance = d;
                point    = intersectPoint;
            }
        }
    }

    return find;
}

}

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

    /*
     * Capture both the edit and its drag parameters privately. A failed
     * candidate must not replace the previous slider state or mesh version.
     */
    percent                                       = std::clamp(percent, 0.0f, 1.0f);
    auto                                candidate = mesh_->MakeSnapshot();
    std::vector<OPCubizationContext::V> changes;
    if (context) {
        changes.reserve(mesh_->VerticesCount());
    }

    auto center = box.GetCenter();

    for (auto v : mesh_->Vertices()) {
        const auto& position = mesh_->GetPosition(v);

        glm::vec3 p = {position[0], position[1], position[2]};

        if (XOS::TS::Math::Equals(p, center)) {
            continue;
        }

        XOS::TS::Math3D::Ray ray(center, p - center);

        glm::vec3 intersectPosition = {0, 0, 0};
        if (!Intersect(box, ray, intersectPosition)) {
            continue;
        }

        if (context) {
            OPCubizationContext::V change;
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
