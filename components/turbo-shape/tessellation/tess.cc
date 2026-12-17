/**
 * @file tess.cc
 * @brief Tess for tessellation.
 */

#include "tess.h"

#include "quad-split.h"

namespace XOS::TS {

/**
 * @brief Initializes the tess from the supplied parameters.
 * @param position Position in model coordinates.
 */
Tess::Tess(const float* position) : position_(position), tess_polygon_3d_(position) {
}

/**
 * @brief Updates a vertex position in model coordinates.
 * @param position Position in model coordinates.
 */
void Tess::SetPosition(const float* position) {
    position_ = position;
    tess_polygon_3d_.SetPosition(position);
}

/**
 * @brief Reports the number of triangles.
 * @return Number of triangles in the active range.
 */
unsigned int Tess::TrianglesCount() const {
    return triangles_.size();
}

/**
 * @brief Retrieves the triangles of the tess.
 * @return Borrowed triangles reference, valid while the underlying storage is unchanged.
 */
const std::vector<std::array<unsigned int, 3>>& Tess::Triangles() const {
    return triangles_;
}

/**
 * @brief Triangulates the current polygon in its projected plane.
 * @param indices Ordered index buffer.
 * @param indicesCount Number of valid index entries.
 * @param mode Select direct emission or the modeling diagonal checks.
 * @throws std::invalid_argument If positions or indices are missing or the ring is too short.
 */
void Tess::Subdivision(const unsigned int* indices, size_t indicesCount, TriangulationMode mode) {
    if (nullptr == position_ || nullptr == indices || indicesCount < 3) {
        throw std::invalid_argument("Triangulation requires positions and at least three indices");
    }

    triangles_.clear();

    if (4 == indicesCount && mode == TriangulationMode::CHECKED) {
        std::array<glm::vec3, 4> positions;
        for (size_t i = 0; i < positions.size(); ++i) {
            const auto offset = static_cast<size_t>(indices[i]) * 3;
            positions[i]      = {position_[offset], position_[offset + 1], position_[offset + 2]};
        }

        uint32_t   result[6];
        const auto written = Detail::SplitQuad(
            positions[0], positions[1], positions[2], positions[3], indices, result);
        triangles_.resize(written / 3);
        for (int i = 0; i < written; i += 3) {
            triangles_[i / 3] = {result[i], result[i + 1], result[i + 2]};
        }
        return;
    }

    tess_polygon_3d_.Subdivision(indices, indicesCount, triangles_, mode);
}

}
