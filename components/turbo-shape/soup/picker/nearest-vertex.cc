/**
 * @file nearest-vertex.cc
 * @brief Nearest vertex for polygon soup.
 */

#include "nearest.h"

namespace XOS::TS {

/**
 * @brief Calculates the vertex.
 * @return Vertex.
 */
int SoupNearest::CalcVertex() const {
    if (!soup_ || soup_->Empty()) {
        return -1;
    }

    if (face_ < 0 || face_ >= soup_->FacesCount()) {
        return -1;
    }

    if (face_indices_count_ < 3) {
        return -1;
    }

    const auto& vertices    = soup_->Vertices();
    const auto& faceIndices = soup_->FacesIndices();

    if (face_indices_offset_ > faceIndices.Count() ||
        face_indices_count_ > faceIndices.Count() - face_indices_offset_) {
        return -1;
    }

    float currentDistance = std::numeric_limits<float>::max();
    int   vertexIndex     = -1;
    for (size_t i = 0; i < face_indices_count_; ++i) {
        auto index = faceIndices[face_indices_offset_ + i];
        if (index >= vertices.Count()) {
            return -1;
        }

        const auto& position = vertices[index];

        auto distance = glm::distance(position, point_);
        if (currentDistance > distance) {
            vertexIndex     = index;
            currentDistance = distance;
        }
    }

    return vertexIndex;
}

}
