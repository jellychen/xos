/**
 * @file op-convex-hull.cc
 * @brief Op convex hull for halfedge mesh.
 */

#include "op.h"

#include "bvh/convex-hull.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Retrieves the convex hull of the deformation editing operation.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> OP::ConvexHull() {
    assert(mesh_);

    XOS::TS::ConvexHull hull;
    for (auto v : mesh_->Vertices()) {
        auto position = mesh_->GetPosition(v);
        hull.AddPoint(position[0], position[1], position[2]);
    }

    hull.Calc();

    size_t verticesCount = hull.GetHullVerticesCount();
    size_t facesCount    = hull.GetHullFacesCount();
    if (verticesCount <= 0 || facesCount <= 0) {
        return {};
    }

    auto mesh = std::make_shared<Mesh>();

    for (const auto& point : hull.Vertices()) {
        mesh->AddVertex(point.x, point.y, point.z);
    }

    for (const auto& face : hull.Faces()) {
        mesh->AddTriangle(
            Vertex(static_cast<IndexType>(face[0])),
            Vertex(static_cast<IndexType>(face[1])),
            Vertex(static_cast<IndexType>(face[2])));
    }

    return mesh;
}

}
