/**
 * @file mesh-geometry.cc
 * @brief Mesh geometry for halfedge mesh.
 */

#include "mesh-geometry.h"

#include <cmath>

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

    /*
     * Integrate the area about a local origin. This avoids a per-face
     * allocation and cancellation of large absolute coordinates.
     */
    const auto&      base = mesh->ToVertexPosition(mesh->GetHalfedge(*face));
    const glm::dvec3 origin(base[0], base[1], base[2]);
    glm::dvec3       normal(0), previous(0);
    for (auto vertex : mesh->Vertices(*face)) {
        const auto& p       = mesh->GetPosition(vertex);
        const auto  current = glm::dvec3(p[0], p[1], p[2]) - origin;
        normal += glm::cross(previous, current);
        previous = current;
    }
    const double length = std::hypot(normal.x, normal.y, normal.z);
    return length > 0 && std::isfinite(length) ? glm::vec3(normal / length) : glm::vec3(0);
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

    glm::dvec3 centroid(0);
    size_t     count = 0;
    for (const auto vertex : mesh->Vertices(*face)) {
        const auto& p = mesh->GetPosition(vertex);
        centroid += glm::dvec3(p[0], p[1], p[2]);
        ++count;
    }

    return count > 0 ? glm::vec3(centroid / double(count)) : glm::vec3(0);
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
    if (nullptr == mesh || nullptr == face || nullptr == edgeStart || nullptr == edgeEnd ||
        !mesh->Available(*face) || !mesh->Available(*edgeStart) || !mesh->Available(*edgeEnd)) {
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
