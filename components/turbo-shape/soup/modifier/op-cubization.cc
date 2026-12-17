/**
 * @file op-cubization.cc
 * @brief Op cubization for polygon soup.
 */

#include "op.h"

#include "base/math/spatial/aabb/box.h"
#include "base/math/spatial/ray.h"
#include "soup/soup.h"
#include "soup/misc/utilities.h"
#include "op-percent-offset-context.h"

namespace XOS::TS {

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
 * @param context Edit state retained between preview and application.
 * @return True if the requested operation succeeds.
 */
bool SoupOP::Cubization(float percent, SoupPercentOffsetContext* context) {
    percent = std::clamp(percent, 0.0f, 1.0f);
    if (XOS::TS::Base::IsZero(percent) && nullptr == context) {
        return false;
    }

    if (!soup_ || soup_->vertices_.Empty()) {
        return false;
    }

    if (context) {
        context->vs_.clear();
        context->percent_ = percent;
    }

    auto box = SoupUtilities::Bounds(soup_);
    if (box.Empty()) {
        return false;
    }
    auto center = box.GetCenter();

    auto&      vertices      = soup_->vertices_;
    const auto verticesCount = vertices.Count();
    assert(verticesCount > 0);

    if (context) {
        context->vs_.reserve(verticesCount);
    }

    for (size_t i = 0; i < verticesCount; ++i) {
        auto& position = vertices[i];
        if (XOS::TS::Math::Equals(position, center)) {
            continue;
        }

        XOS::TS::Math3D::Ray ray(center, position - center);

        glm::vec3 intersectPosition = {0, 0, 0};
        if (!Intersect(box, ray, intersectPosition)) {
            continue;
        }

        if (context) {
            SoupPercentOffsetContext::V change;
            change.vertex_ = i;
            change.start_  = position;
            change.target_ = intersectPosition;
            context->vs_.emplace_back(change);
        }

        if (!XOS::TS::Base::IsZero(percent)) {
            position = (1 - percent) * position + percent * intersectPosition;
        }
    }

    if (!XOS::TS::Base::IsZero(percent)) {
        soup_->vertices_normal_.Clear();
        soup_->faces_normal_.Clear();
    }

    return true;
}

}
