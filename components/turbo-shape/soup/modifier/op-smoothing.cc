/**
 * @file op-smoothing.cc
 * @brief Op smoothing for polygon soup.
 */

#include "op.h"

#include "soup/soup.h"
#include "op-percent-offset-context.h"

#include <cmath>

namespace XOS::TS {

/**
 * @brief Applies the smoothing operation to the current selection.
 * @param blending Blending.
 * @param context Edit state retained between preview and application.
 * @return True if the requested operation succeeds.
 */
bool SoupOP::Smoothing(float blending, SoupPercentOffsetContext* context) {
    if (!std::isfinite(blending) || !soup_ || (context && context->soup_.get() != soup_) ||
        soup_->Empty() || !soup_->Check()) {
        return false;
    }

    blending = std::clamp(blending, 0.f, 1.0f);
    if (XOS::TS::Base::IsZero(blending) && nullptr == context) {
        return false;
    }

    auto                                     vertices = soup_->vertices_;
    std::vector<SoupPercentOffsetContext::V> changes;
    if (context) {
        changes.reserve(vertices.Count());
    }
    const auto& facesVerticesStart    = soup_->faces_vertices_start_;
    const auto& facesVerticesCount    = soup_->faces_vertices_count_;
    const auto& facesIndices          = soup_->faces_indices_;
    bool        hasFacesVerticesStart = !facesVerticesStart.Empty();
    const auto  verticesCount         = vertices.Count();
    assert(verticesCount > 0);
    const auto facesCount = facesVerticesCount.Count();
    assert(facesCount > 0);

    std::vector<glm::vec3> verticesNewPosition;
    verticesNewPosition.resize(verticesCount);
    for (size_t i = 0; i < verticesCount; ++i) {
        verticesNewPosition[i] = glm::vec3(0, 0, 0);
    }
    std::vector<float> verticesDistance;
    verticesDistance.resize(verticesCount, 0);

    size_t offset = 0;
    for (size_t i = 0; i < facesCount; ++i) {
        auto count = facesVerticesCount[i];
        if (hasFacesVerticesStart) {
            offset = facesVerticesStart[i];
        }

        for (size_t j = 0; j < count; ++j) {
            auto        a  = facesIndices[offset + j];
            auto        b  = facesIndices[offset + (j + 1) % count];
            const auto& pa = vertices[a];
            const auto& pb = vertices[b];
            verticesDistance[b] += glm::distance(pa, pb);
        }

        if (!hasFacesVerticesStart) {
            offset += count;
        }
    }

    offset = 0;
    for (size_t i = 0; i < facesCount; ++i) {
        auto count = facesVerticesCount[i];
        if (hasFacesVerticesStart) {
            offset = facesVerticesStart[i];
        }

        for (size_t j = 0; j < count; ++j) {
            auto        a        = facesIndices[offset + j];
            auto        b        = facesIndices[offset + (j + 1) % count];
            const auto& pa       = vertices[a];
            const auto& pb       = vertices[b];
            const auto& distance = glm::distance(pa, pb);
            if (XOS::TS::Base::IsZero(verticesDistance[b])) {
                continue;
            }
            float w = distance / verticesDistance[b];
            verticesNewPosition[b] += pa * w;
        }

        if (!hasFacesVerticesStart) {
            offset += count;
        }
    }

    for (size_t i = 0; i < verticesCount; ++i) {
        auto& position    = vertices[i];
        auto& positionNew = verticesNewPosition[i];
        if (XOS::TS::Base::IsZero(verticesDistance[i])) {
            positionNew = position;
        }

        if (context) {
            SoupPercentOffsetContext::V change;
            change.vertex_ = i;
            change.start_  = position;
            change.target_ = positionNew;
            changes.emplace_back(change);
        }

        if (!XOS::TS::Base::IsZero(blending)) {
            position = (1.0f - blending) * position + blending * positionNew;
        }
    }

    if (!XOS::TS::Base::IsZero(blending) && !soup_->TryCommitPositions(vertices)) {
        return false;
    }
    if (context) {
        context->vertex_count_ = verticesCount;
        context->vs_           = std::move(changes);
        context->percent_      = blending;
    }

    return true;
}

}
