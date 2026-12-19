/**
 * @file op-sphericize.cc
 * @brief Op sphericize for polygon soup.
 */

#include "op.h"

#include "base/math/spatial/aabb/box.h"
#include "base/math/spatial/ray.h"
#include "soup/soup.h"
#include "soup/misc/utilities.h"
#include "op-percent-offset-context.h"

#include <cmath>

namespace XOS::TS {

/**
 * @brief Applies the sphericize operation to the current selection.
 * @param percent Relative amount as a fraction of the reference value.
 * @param context Edit state retained between preview and application.
 * @return True if the requested operation succeeds.
 */
bool SoupOP::Sphericize(float percent, SoupPercentOffsetContext* context) {
    if (!std::isfinite(percent) || !soup_ || (context && context->soup_.get() != soup_) ||
        soup_->Empty() || !soup_->Check()) {
        return false;
    }

    percent = std::clamp(percent, 0.0f, 1.0f);
    if (XOS::TS::Base::IsZero(percent) && nullptr == context) {
        return false;
    }

    auto                                     vertices = soup_->vertices_;
    std::vector<SoupPercentOffsetContext::V> changes;
    if (context) {
        changes.reserve(vertices.Count());
    }
    const auto verticesCount = vertices.Count();
    assert(verticesCount > 0);

    glm::vec3 p     = {0, 0, 0};
    size_t    count = 0;
    for (size_t i = 0; i < verticesCount; ++i) {
        p = (float)count / (float)(count + 1) * p + vertices[i] / (float)(count + 1);
        count++;
    }

    float r = std::numeric_limits<float>::min();
    for (size_t i = 0; i < verticesCount; ++i) {
        auto d = glm::distance(vertices[i], p);
        if (d >= r) {
            r = d;
        }
    }

    for (size_t i = 0; i < verticesCount; ++i) {
        auto& position = vertices[i];
        if (XOS::TS::Math::Equals(position, p)) {
            continue;
        }

        glm::vec3 intersectPosition;
        glm::vec3 intersectNormal;
        if (!glm::intersectRaySphere(
                p, glm::normalize(position - p), p, r, intersectPosition, intersectNormal)) {
            continue;
        }

        if (context) {
            SoupPercentOffsetContext::V change;
            change.vertex_ = i;
            change.start_  = position;
            change.target_ = intersectPosition;
            changes.emplace_back(change);
        }

        if (!XOS::TS::Base::IsZero(percent)) {
            position = (1 - percent) * position + percent * intersectPosition;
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
