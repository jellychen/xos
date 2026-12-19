/**
 * @file op-planarization.cc
 * @brief Op planarization for halfedge mesh.
 */

#include "op.h"

#include "surface/operator/vertex-motion.h"

#include "base/math/spatial/plane.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Applies the planarization operation to the current selection.
 * @param face Face to process.
 * @return True if the requested operation succeeds.
 */
bool OP::Planarization(const Face face) {
    if (!mesh_ || !mesh_->Available(face)) {
        return false;
    }

    auto normal = CalcNormal(face);
    if (!(glm::length(normal) > 0)) {
        return false;
    }

    auto h = mesh_->GetHalfedge(face);
    auto v = mesh_->ToVertex(h);
    auto p = ToGLM(mesh_->GetPosition(v));

    Surface::Detail::VertexMotion motion(*mesh_);
    XOS::TS::Math3D::Plane        plane(normal, p);

    for (auto v : mesh_->Vertices(face)) {
        auto p0 = ToGLM(mesh_->GetPosition(v));

        auto p1 = plane.ProjectionPoint(p0);

        motion.Set(v, Point(p1.x, p1.y, p1.z));
    }

    return static_cast<bool>(motion.Apply());
}

/**
 * @brief Applies the planarization operation to the current selection.
 * @param face Face to process.
 * @param count Number of entries to process.
 * @return True if the requested operation succeeds.
 */
bool OP::Planarization(const Face* face, size_t count) {
    if (!mesh_ || nullptr == face || 0 == count) {
        return false;
    }

    unsigned int faceCount = 0;

    glm::vec3 dir = {0, 0, 0};
    for (size_t i = 0; i < count; ++i) {
        auto f = face[i];
        if (!mesh_->Available(f)) {
            return false;
        }

        ++faceCount;

        dir += CalcNormal(f);
    }

    if (0 == faceCount) {
        return false;
    }

    const float length = glm::length(dir);
    if (!(length > Base::kEpsilon * faceCount) || !std::isfinite(length)) {
        return false;
    }
    dir /= length;

    std::vector<Vertex> vertices;
    if (!StatisticsAllVertices(face, count, vertices) || vertices.empty()) {
        return false;
    }

    glm::vec3 center = {0, 0, 0};
    for (auto v : vertices) {
        center += ToGLM(mesh_->GetPosition(v));
    }
    center.x /= vertices.size();
    center.y /= vertices.size();
    center.z /= vertices.size();

    Surface::Detail::VertexMotion motion(*mesh_);
    motion.Reserve(vertices.size());
    XOS::TS::Math3D::Plane plane(dir, center);

    for (auto v : vertices) {
        auto p0 = ToGLM(mesh_->GetPosition(v));

        auto p1 = plane.ProjectionPoint(p0);

        motion.Set(v, Point(p1.x, p1.y, p1.z));
    }

    return static_cast<bool>(motion.Apply());
}

}
