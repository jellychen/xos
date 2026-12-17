/**
 * @file mesh-geometry.cc
 * @brief Mesh geometry for halfedge mesh.
 */

#include "mesh-geometry.h"

namespace XOS::TS::Surface::Chamfer::E {

/**
 * @brief Converts the input to vec3.
 * @param point Point in model coordinates.
 * @return Computed vec3.
 */
glm::vec3 ToVec3(const Point* point) {
    if (nullptr == point) {
        return {};
    }

    return {(*point)[0], (*point)[1], (*point)[2]};
}

/**
 * @brief Converts the input to point.
 * @param point Point in model coordinates.
 * @return Point.
 */
Point ToPoint(const glm::vec3* point) {
    if (nullptr == point) {
        return {};
    }

    return Point(point->x, point->y, point->z);
}

/**
 * @brief Applies the normalize or zero operation to the current selection.
 * @param vector Vector.
 * @return Normalize or zero.
 */
glm::vec3 NormalizeOrZero(const glm::vec3* vector) {
    if (nullptr == vector) {
        return {};
    }
    const float length = glm::length(*vector);
    if (length <= 0.0f || !std::isfinite(length)) {
        return {};
    }

    return *vector / length;
}

/**
 * @brief Evaluates the oriented unit normal of a polygon.
 * @param mesh Surface mesh borrowed for the operation.
 * @param face Face to process.
 * @return Unit normal in model space.
 */
glm::vec3 FaceNormal(const Mesh* mesh, const Face* face) {
    if (nullptr == mesh || nullptr == face || !mesh->Available(*face)) {
        return {};
    }

    glm::vec3           normal{0, 0, 0};
    std::vector<Vertex> vertices;
    vertices.reserve(mesh->Valence(*face));
    for (const auto vertex : mesh->Vertices(*face)) {
        vertices.emplace_back(vertex);
    }

    for (size_t i = 0; i < vertices.size(); ++i) {
        const auto p0 = ToVec3(&mesh->GetPosition(vertices[i]));
        const auto p1 = ToVec3(&mesh->GetPosition(vertices[(i + 1) % vertices.size()]));
        normal.x += (p0.y - p1.y) * (p0.z + p1.z);
        normal.y += (p0.z - p1.z) * (p0.x + p1.x);
        normal.z += (p0.x - p1.x) * (p0.y + p1.y);
    }

    return NormalizeOrZero(&normal);
}

/**
 * @brief Applies the face centroid operation to the current selection.
 * @param mesh Surface mesh borrowed for the operation.
 * @param face Face to process.
 * @return Face centroid.
 */
glm::vec3 FaceCentroid(const Mesh* mesh, const Face* face) {
    if (nullptr == mesh || nullptr == face || !mesh->Available(*face)) {
        return {};
    }

    glm::vec3 centroid{0, 0, 0};
    size_t    count = 0;
    for (const auto vertex : mesh->Vertices(*face)) {
        centroid += ToVec3(&mesh->GetPosition(vertex));
        ++count;
    }

    return count > 0 ? centroid / static_cast<float>(count) : centroid;
}

/**
 * @brief Applies the face inward direction operation to the current selection.
 * @param mesh Surface mesh borrowed for the operation.
 * @param face Face to process.
 * @param edgeStart Edge start.
 * @param edgeEnd Edge end.
 * @return Face inward direction.
 */
glm::vec3 FaceInwardDirection(
    const Mesh*   mesh,
    const Face*   face,
    const Vertex* edgeStart,
    const Vertex* edgeEnd) {
    if (nullptr == mesh || nullptr == face || nullptr == edgeStart || nullptr == edgeEnd) {
        return {};
    }

    const auto p0      = ToVec3(&mesh->GetPosition(*edgeStart));
    const auto p1      = ToVec3(&mesh->GetPosition(*edgeEnd));
    auto       edgeDir = p1 - p0;
    edgeDir            = NormalizeOrZero(&edgeDir);
    auto normal        = FaceNormal(mesh, face);
    auto inward        = glm::cross(normal, edgeDir);
    inward             = NormalizeOrZero(&inward);

    const auto mid    = (p0 + p1) * 0.5f;
    const auto center = FaceCentroid(mesh, face);
    if (glm::dot(inward, center - mid) < 0.0f) {
        inward *= -1.0f;
    }

    return inward;
}

}
