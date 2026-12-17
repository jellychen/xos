/**
 * @file op-planarization.cc
 * @brief Op planarization for halfedge mesh.
 */

#include "op.h"

#include "base/math/spatial/plane.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Applies the planarization operation to the current selection.
 * @param face Face to process.
 * @return True if the requested operation succeeds.
 */
bool OP::Planarization(const Face face) {
    assert(mesh_);
    if (!mesh_->IsValid(face) || mesh_->IsDeleted(face)) {
        return false;
    }

    auto normal = CalcNormal(face);

    auto h = mesh_->GetHalfedge(face);
    auto v = mesh_->ToVertex(h);
    auto p = ToGLM(mesh_->GetPosition(v));

    XOS::TS::Math3D::Plane plane(normal, p);

    for (auto v : mesh_->Vertices(face)) {
        auto p0 = ToGLM(mesh_->GetPosition(v));

        auto p1 = plane.ProjectionPoint(p0);

        mesh_->SetPosition(v, Point(p1.x, p1.y, p1.z));
    }

    return true;
}

/**
 * @brief Applies the planarization operation to the current selection.
 * @param face Face to process.
 * @param count Number of entries to process.
 * @return True if the requested operation succeeds.
 */
bool OP::Planarization(const Face* face, size_t count) {
    assert(mesh_);
    if (nullptr == face || 0 == count) {
        return false;
    }

    unsigned int faceCount = 0;

    glm::vec3 dir = {0, 0, 0};
    for (size_t i = 0; i < count; ++i) {
        auto f = face[i];
        if (!mesh_->IsValid(f) || mesh_->IsDeleted(f)) {
            continue;
        }

        ++faceCount;

        dir += CalcNormal(f);
    }

    if (0 == faceCount) {
        return false;
    }

    dir = glm::normalize(dir);

    std::vector<Vertex> vertices;
    std::vector<bool>   verticesBitFlag;
    verticesBitFlag.resize(mesh_->VerticesSize(), false);
    for (size_t i = 0; i < count; ++i) {
        auto f = face[i];
        if (!mesh_->IsValid(f) || mesh_->IsDeleted(f)) {
            continue;
        }

        for (auto v : mesh_->Vertices(f)) {
            if (verticesBitFlag[v.Index()]) {
                continue;
            }
            verticesBitFlag[v.Index()] = true;
            vertices.emplace_back(v);
        }
    }

    glm::vec3 center = {0, 0, 0};
    for (auto v : vertices) {
        center += ToGLM(mesh_->GetPosition(v));
    }
    center.x /= vertices.size();
    center.y /= vertices.size();
    center.z /= vertices.size();

    XOS::TS::Math3D::Plane plane(dir, center);

    for (auto v : vertices) {
        auto p0 = ToGLM(mesh_->GetPosition(v));

        auto p1 = plane.ProjectionPoint(p0);

        mesh_->SetPosition(v, Point(p1.x, p1.y, p1.z));
    }

    return true;
}

}
