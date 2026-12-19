/**
 * @file op-normal-offset.cc
 * @brief Op normal offset for polygon soup.
 */

#include "op.h"

#include "soup/soup.h"
#include "op-normal-offset-context.h"

#include <cmath>

namespace XOS::TS {

/**
 * @brief Applies the normal offset operation to the current selection.
 * @param offset Displacement or starting offset.
 * @param context Edit state retained between preview and application.
 * @return True if the requested operation succeeds.
 */
bool SoupOP::NormalOffset(float offset, SoupNormalOffsetContext* context) {
    if (!std::isfinite(offset) || !soup_ || (context && context->soup_.get() != soup_) ||
        soup_->Empty() || !soup_->Check()) {
        return false;
    }

    if (XOS::TS::Base::IsZero(offset) && nullptr == context) {
        return false;
    }

    /*
     * Move only newly computed normals into private storage. The input's
     * cached columns must survive a rejected displacement unchanged.
     */
    Span::XContainer<Span::Vec3F32> calculated;
    if (soup_->vertices_normal_.Empty()) {
        const bool cached = !soup_->faces_normal_.Empty();
        try {
            soup_->CalcVerticesNormal();
            calculated = std::move(soup_->vertices_normal_);
        } catch (...) {
            soup_->vertices_normal_.Clear();
            if (!cached) {
                soup_->faces_normal_.Clear();
            }
            throw;
        }
        if (!cached) {
            soup_->faces_normal_.Clear();
        }
    }

    auto                                    vertices = soup_->vertices_;
    std::vector<SoupNormalOffsetContext::V> changes;
    if (context) {
        changes.reserve(vertices.Count());
    }
    const auto& verticesNormal =
        soup_->vertices_normal_.Empty() ? calculated : soup_->vertices_normal_;
    const auto verticesCount = vertices.Count();
    assert(verticesCount > 0);
    if (verticesCount != verticesNormal.Count()) {
        return false;
    }

    for (size_t i = 0; i < verticesCount; ++i) {
        auto& position = vertices[i];

        auto& normal = verticesNormal[i];

        if (context) {
            changes.emplace_back();
            auto& ref   = changes.back();
            ref.vertex_ = i;
            ref.start_  = position;
            ref.dir_    = normal;
        }

        if (!XOS::TS::Base::IsZero(offset)) {
            position += normal * offset;
        }
    }

    if (!XOS::TS::Base::IsZero(offset) && !soup_->TryCommitPositions(vertices)) {
        return false;
    }
    if (context) {
        context->vertex_count_ = verticesCount;
        context->vs_           = std::move(changes);
        context->offset_       = offset;
    }

    return true;
}

}
