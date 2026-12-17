/**
 * @file op-normal-offset.cc
 * @brief Op normal offset for polygon soup.
 */

#include "op.h"

#include "soup/soup.h"
#include "op-normal-offset-context.h"

namespace XOS::TS {

/**
 * @brief Applies the normal offset operation to the current selection.
 * @param offset Displacement or starting offset.
 * @param context Edit state retained between preview and application.
 * @return True if the requested operation succeeds.
 */
bool SoupOP::NormalOffset(float offset, SoupNormalOffsetContext* context) {
    if (XOS::TS::Base::IsZero(offset) && nullptr == context) {
        return false;
    }

    if (context) {
        context->vs_.clear();
        context->offset_ = offset;
    }

    if (!soup_ || soup_->vertices_.Empty()) {
        return false;
    }

    soup_->CalcVerticesNormalIfNeed();

    auto&      vertices       = soup_->vertices_;
    auto&      verticesNormal = soup_->vertices_normal_;
    const auto verticesCount  = vertices.Count();
    assert(verticesCount > 0);
    assert(verticesCount == verticesNormal.Count());

    if (context) {
        context->vs_.reserve(verticesCount);
    }

    for (size_t i = 0; i < verticesCount; ++i) {
        auto& position = vertices[i];

        auto& normal = verticesNormal[i];

        if (context) {
            context->vs_.emplace_back();
            auto& ref   = context->vs_.back();
            ref.vertex_ = i;
            ref.start_  = position;
            ref.dir_    = normal;
        }

        if (!XOS::TS::Base::IsZero(offset)) {
            auto p     = normal * offset + position;
            position.x = p.x;
            position.y = p.y;
            position.z = p.z;
        }
    }

    if (!XOS::TS::Base::IsZero(offset)) {
        soup_->vertices_normal_.Clear();
        soup_->faces_normal_.Clear();
    }

    return true;
}

}
