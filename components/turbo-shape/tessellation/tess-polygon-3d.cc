/**
 * @file tess-polygon-3d.cc
 * @brief Tess polygon 3d for tessellation.
 */

#include "tess-polygon-3d.h"

namespace XOS::TS {

/**
 * @brief Initializes the tess polygon3D from the supplied parameters.
 * @param position Position in model coordinates.
 */
TessPolygon3D::TessPolygon3D(const float* position) : position_(position) {
}

/**
 * @brief Updates a vertex position in model coordinates.
 * @param position Position in model coordinates.
 */
void TessPolygon3D::SetPosition(const float* position) {
    position_ = position;
}

/**
 * @brief Triangulates the current polygon in its projected plane.
 * @param indices Ordered index buffer.
 * @param indicesCount Number of valid index entries.
 * @param triangles Triangles in input order.
 * @param mode Direct emits every corner without polygon rejection.
 */
void TessPolygon3D::Subdivision(
    const unsigned int*                       indices,
    size_t                                    indicesCount,
    std::vector<std::array<unsigned int, 3>>& triangles,
    TriangulationMode                         mode) {
    triangles.clear();
    if (!position_ || !indices || indicesCount < 3 || indicesCount > UINT32_MAX) {
        return;
    }
    if (mode == TriangulationMode::DIRECT) {
        for (size_t i = 0; i < indicesCount; ++i) {
            const auto p = Position(indices[i]);
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                return;
            }
        }
        triangles.reserve(indicesCount - 2);
        direct_.Run(
            uint32_t(indicesCount),
            [&](uint32_t i) { return Position(indices[i]); },
            [&](uint32_t a, uint32_t b, uint32_t c) {
                triangles.push_back({indices[a], indices[b], indices[c]});
            });
        return;
    }
    if (indicesCount == 3) {
        triangles.push_back({indices[0], indices[1], indices[2]});
        return;
    }

    glm::dvec3 normal(0.0);
    glm::dvec3 previous(Position(indices[indicesCount - 1]));
    for (size_t i = 0; i < indicesCount; ++i) {
        const glm::dvec3 current(Position(indices[i]));
        if (!std::isfinite(current.x) || !std::isfinite(current.y) || !std::isfinite(current.z)) {
            return;
        }
        normal.x += (previous.y - current.y) * (previous.z + current.z);
        normal.y += (previous.z - current.z) * (previous.x + current.x);
        normal.z += (previous.x - current.x) * (previous.y + current.y);
        previous = current;
    }

    const auto absNormal = glm::abs(normal);
    size_t     u = 0, v = 1;
    if (absNormal.x >= absNormal.y && absNormal.x >= absNormal.z) {
        u = 1;
        v = 2;
    } else if (absNormal.y >= absNormal.z) {
        v = 2;
    }

    auto& polygon = polygon_;
    polygon.clear();
    polygon.reserve(indicesCount);
    for (size_t i = 0; i < indicesCount; ++i) {
        const auto position = Position(indices[i]);
        polygon.emplace_back(position[u], position[v]);
    }

    const auto triangulated = clipper_.Clip(polygon_);
    triangles.resize(triangulated.size() / 3);
    for (size_t i = 0; i < triangles.size(); ++i) {
        const auto offset = i * 3;
        triangles[i]      = {
            indices[triangulated[offset]],
            indices[triangulated[offset + 1]],
            indices[triangulated[offset + 2]],
        };
    }
}

}
