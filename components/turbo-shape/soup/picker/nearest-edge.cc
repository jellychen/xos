/**
 * @file nearest-edge.cc
 * @brief Nearest edge for polygon soup.
 */

#include "nearest.h"

#include "base/math/spatial/line-segment.h"

namespace XOS::TS {

/**
 * @brief Calculates the edge.
 * @return Computed soup edge key.
 */
SoupEdgeKey SoupNearest::CalcEdge() const {
    if (!soup_ || soup_->Empty()) {
        return {};
    }

    if (face_ < 0 || face_ >= soup_->FacesCount()) {
        return {};
    }

    if (face_indices_count_ < 3) {
        return {};
    }

    const auto& vertices    = soup_->Vertices();
    const auto& faceIndices = soup_->FacesIndices();

    if (face_indices_offset_ > faceIndices.Count() ||
        face_indices_count_ > faceIndices.Count() - face_indices_offset_) {
        return {};
    }

    float                        currentDistance = std::numeric_limits<float>::max();
    int                          v0              = -1;
    int                          v1              = -1;
    XOS::TS::Math3D::LineSegment lineSegment;
    for (size_t i = 0; i < face_indices_count_; ++i) {
        const auto a0 = faceIndices[face_indices_offset_ + i];
        const auto b0 = faceIndices[face_indices_offset_ + (i + 1) % face_indices_count_];
        if (a0 >= vertices.Count() || b0 >= vertices.Count()) {
            return {};
        }
        const auto& a = vertices[a0];
        const auto& b = vertices[b0];

        lineSegment.Set(a, b);

        auto distance = lineSegment.Disntace(point_);
        if (distance >= currentDistance) {
            continue;
        }

        currentDistance = distance;
        v0              = a0;
        v1              = b0;
    }

    if (v0 >= 0 && v1 >= 0) {
        return SoupEdgeKey(v0, v1, true);
    }

    return {};
}

}
