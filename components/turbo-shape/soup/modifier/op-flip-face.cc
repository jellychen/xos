/**
 * @file op-flip-face.cc
 * @brief Op flip face for polygon soup.
 */

#include "op.h"

#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Flips the face.
 */
void SoupOP::FlipFace() {
    if (!soup_ || soup_->Empty()) {
        return;
    }

    auto&       verticesNormal     = soup_->vertices_normal_;
    auto&       facesIndices       = soup_->faces_indices_;
    const auto& facesVerticesStart = soup_->faces_vertices_start_;
    const auto& facesVerticesCount = soup_->faces_vertices_count_;
    const auto  facesCount         = facesVerticesCount.Count();
    assert(facesCount > 0);
    bool hasFacesVerticesStart = !facesVerticesStart.Empty();

    size_t offset = 0;
    for (size_t i = 0; i < facesCount; ++i) {
        auto count = facesVerticesCount[i];

        if (hasFacesVerticesStart) {
            offset = facesVerticesStart[i];
        }

        size_t mid = count / 2;
        for (size_t j = 0; j < mid; ++j) {
            const auto a = offset + j;
            const auto b = offset + count - 1 - j;

            const auto t    = facesIndices[a];
            facesIndices[a] = facesIndices[b];
            facesIndices[b] = t;
        }

        if (!hasFacesVerticesStart) {
            offset += count;
        }
    }

    if (!verticesNormal.Empty()) {
        size_t count = verticesNormal.Count();
        for (size_t i = 0; i < count; ++i) {
            auto& ref = verticesNormal[i];
            ref *= -1.0f;
        }
    }

    auto& facesNormal = soup_->faces_normal_;
    for (size_t i = 0; i < facesNormal.Count(); ++i) {
        facesNormal[i] *= -1.0f;
    }
}

}
