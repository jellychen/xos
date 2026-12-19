/**
 * @file op-taper.cc
 * @brief Op taper for polygon soup.
 */

#include "op.h"

#include "soup/soup.h"
#include "soup/misc/utilities.h"
#include "op-taper-context.h"

#include <cmath>

namespace XOS::TS {

/**
 * @brief Applies the taper operation to the current selection.
 * @param percent Relative amount as a fraction of the reference value.
 * @param dir Direction vector.
 * @param context Edit state retained between preview and application.
 * @return True if the requested operation succeeds.
 */
bool SoupOP::Taper(float percent, XOS::TS::Math3D::CoordinateDir dir, SoupTaperContext* context) {
    if (!std::isfinite(percent) || !soup_ || (context && context->soup_.get() != soup_) ||
        soup_->Empty() || !soup_->Check()) {
        return false;
    }

    /*
     * Clamp the percent value to [0, 1].
     */
    percent = std::clamp(percent, 0.0f, 1.0f);

    auto box = SoupUtilities::Bounds(soup_);
    if (box.Empty()) {
        return false;
    }

    auto boxMin = box.GetMin();
    auto boxMax = box.GetMax();

    glm::vec3 s0 = {0, 0, 0};
    glm::vec3 s1 = {0, 0, 0};

    switch (dir) {
    case XOS::TS::Math3D::CoordinateDir::NX: {
        s0.x = boxMin.x;
        s1.x = boxMax.x;
        s0.y = s1.y = 0.5 * (boxMin.y + boxMax.y);
        s0.z = s1.z = 0.5 * (boxMin.z + boxMax.z);
    } break;

    case XOS::TS::Math3D::CoordinateDir::PX: {
        s0.x = boxMax.x;
        s1.x = boxMin.x;
        s0.y = s1.y = 0.5 * (boxMin.y + boxMax.y);
        s0.z = s1.z = 0.5 * (boxMin.z + boxMax.z);
    } break;

    case XOS::TS::Math3D::CoordinateDir::NY: {
        s0.y = boxMin.y;
        s1.y = boxMax.y;
        s0.x = s1.x = 0.5 * (boxMin.x + boxMax.x);
        s0.z = s1.z = 0.5 * (boxMin.z + boxMax.z);
    } break;

    case XOS::TS::Math3D::CoordinateDir::PY: {
        s0.y = boxMax.y;
        s1.y = boxMin.y;
        s0.x = s1.x = 0.5 * (boxMin.x + boxMax.x);
        s0.z = s1.z = 0.5 * (boxMin.z + boxMax.z);
    } break;

    case XOS::TS::Math3D::CoordinateDir::NZ: {
        s0.z = boxMin.z;
        s1.z = boxMax.z;
        s0.x = s1.x = 0.5 * (boxMin.x + boxMax.x);
        s0.y = s1.y = 0.5 * (boxMin.y + boxMax.y);
    } break;

    case XOS::TS::Math3D::CoordinateDir::PZ: {
        s0.z = boxMax.z;
        s1.z = boxMin.z;
        s0.x = s1.x = 0.5 * (boxMin.x + boxMax.x);
        s0.y = s1.y = 0.5 * (boxMin.y + boxMax.y);
    } break;
    }

    auto                             vertices = soup_->vertices_;
    std::vector<SoupTaperContext::V> changes;
    if (context) {
        changes.reserve(vertices.Count());
    }
    const auto verticesCount = vertices.Count();
    assert(verticesCount > 0);

    auto s0s1       = s1 - s0;
    auto s0s1Length = glm::length(s0s1);
    if (XOS::TS::Base::IsZero(s0s1Length)) {
        return false;
    }
    auto s0s1Dir = s0s1 / s0s1Length;
    for (size_t i = 0; i < verticesCount; ++i) {
        auto& position = vertices[i];
        auto  dir0     = position - s0;
        auto  s        = glm::dot(dir0, s0s1Dir);

        glm::vec3 dir;
        if (XOS::TS::Base::IsZero(s) || s < 0) {
            dir = -dir0;
        } else {
            dir = (s0s1 * s / s0s1Length - dir0) * (s0s1Length - s) / s0s1Length;
        }

        if (context) {
            changes.emplace_back();
            auto& ref   = changes.back();
            ref.vertex_ = i;
            ref.start_  = position;
            ref.dir_    = dir;
        }

        if (!XOS::TS::Base::IsZero(percent)) {
            position = position + dir * percent;
        }
    }

    if (!XOS::TS::Base::IsZero(percent) && !soup_->TryCommitPositions(vertices)) {
        return false;
    }
    if (context) {
        context->vertex_count_ = verticesCount;
        context->vs_           = std::move(changes);
        context->percent_      = percent;
    }

    return true;
}

}
