/**
 * @file op-contort.cc
 * @brief Op contort for polygon soup.
 */

#include "op.h"

#include "soup/soup.h"
#include "soup/misc/utilities.h"
#include "op-contort-context.h"

#include <cmath>

namespace XOS::TS {

/**
 * @brief Applies the contort operation to the current selection.
 * @param angle Absolute twist angle in degrees.
 * @param dir Direction vector.
 * @param context Edit state retained between preview and application.
 * @return True if the requested operation succeeds.
 */
bool SoupOP::Contort(float angle, XOS::TS::Math3D::CoordinateDir dir, SoupContortContext* context) {
    if (!std::isfinite(angle) || !soup_ || (context && context->soup_.get() != soup_) ||
        soup_->Empty() || !soup_->Check()) {
        return false;
    }

    if (XOS::TS::Base::IsZero(angle) && nullptr == context) {
        return false;
    }

    auto box = SoupUtilities::Bounds(soup_);
    if (box.Empty()) {
        return false;
    }

    auto boxMin = box.GetMin();
    auto boxMax = box.GetMax();

    auto      rotationAxis = XOS::TS::Math3D::DirVector(dir);
    glm::vec3 s0           = {0, 0, 0};
    glm::vec3 s1           = {0, 0, 0};
    switch (dir) {
    case XOS::TS::Math3D::CoordinateDir::PX: {
        s0.x = boxMin.x;
        s1.x = boxMax.x;
        s0.y = s1.y = 0.5 * (boxMin.y + boxMax.y);
        s0.z = s1.z = 0.5 * (boxMin.z + boxMax.z);
    } break;

    case XOS::TS::Math3D::CoordinateDir::PY: {
        s0.y = boxMin.y;
        s1.y = boxMax.y;
        s0.x = s1.x = 0.5 * (boxMin.x + boxMax.x);
        s0.z = s1.z = 0.5 * (boxMin.z + boxMax.z);
    } break;

    case XOS::TS::Math3D::CoordinateDir::PZ: {
        s0.z = boxMin.z;
        s1.z = boxMax.z;
        s0.x = s1.x = 0.5 * (boxMin.x + boxMax.x);
        s0.y = s1.y = 0.5 * (boxMin.y + boxMax.y);
    } break;

    case XOS::TS::Math3D::CoordinateDir::NX: {
        s0.x = boxMax.x;
        s1.x = boxMin.x;
        s0.y = s1.y = 0.5 * (boxMin.y + boxMax.y);
        s0.z = s1.z = 0.5 * (boxMin.z + boxMax.z);
    } break;

    case XOS::TS::Math3D::CoordinateDir::NY: {
        s0.y = boxMax.y;
        s1.y = boxMin.y;
        s0.x = s1.x = 0.5 * (boxMin.x + boxMax.x);
        s0.z = s1.z = 0.5 * (boxMin.z + boxMax.z);
    } break;

    case XOS::TS::Math3D::CoordinateDir::NZ: {
        s0.z = boxMax.z;
        s1.z = boxMin.z;
        s0.x = s1.x = 0.5 * (boxMin.x + boxMax.x);
        s0.y = s1.y = 0.5 * (boxMin.y + boxMax.y);
    } break;
    }

    auto                               vertices = soup_->vertices_;
    std::vector<SoupContortContext::V> changes;
    if (context) {
        changes.reserve(vertices.Count());
    }
    const auto verticesCount = vertices.Count();
    assert(verticesCount > 0);

    auto l0 = glm::distance(s0, s1);
    if (XOS::TS::Base::IsZero(l0)) {
        return false;
    }

    for (size_t i = 0; i < verticesCount; ++i) {
        auto& position = vertices[i];
        auto  l1       = glm::dot(rotationAxis, s1 - position);
        auto  w0       = (float)l1 / (float)l0;
        auto  w1       = 1.0 - 2 * w0;

        if (context) {
            changes.emplace_back();
            auto& ref   = changes.back();
            ref.start_  = position;
            ref.vertex_ = i;
            ref.weight_ = w1;
        }

        if (!XOS::TS::Base::IsZero(angle)) {
            auto m   = glm::rotate(glm::mat4(1.0), glm::radians(angle) * (float)w1, rotationAxis);
            position = XOS::TS::Math::Transform(m, position, true);
        }
    }

    if (!XOS::TS::Base::IsZero(angle) && !soup_->TryCommitPositions(vertices)) {
        return false;
    }
    if (context) {
        context->vertex_count_     = verticesCount;
        context->vs_               = std::move(changes);
        context->rotate_angle_     = angle;
        context->axis_of_rotation_ = rotationAxis;
    }

    return true;
}

}
