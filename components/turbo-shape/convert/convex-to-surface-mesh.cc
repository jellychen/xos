/**
 * @file convex-to-surface-mesh.cc
 * @brief Convex to surface mesh for model conversion.
 */

#include "convex.h"

#include "bvh/convex-hull.h"
#include "surface/mesh.h"

namespace XOS::TS::Convert {

/**
 * @brief Builds an editable halfedge mesh from the input geometry.
 * @param hull Convex hull geometry.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Surface::Mesh> Convex::ToMesh(const ConvexHull* hull) {
    if (!hull || 0 == hull->GetHullFacesCount()) {
        return {};
    }

    auto vc = hull->GetHullVerticesCount();
    auto fc = hull->GetHullFacesCount();

    auto mesh = std::make_shared<Surface::Mesh>();

    float position[3] = {0, 0, 0};
    for (int i = 0; i < vc; ++i) {
        if (!hull->GetHullVertex(i, position)) {
            return {};
        }
        mesh->AddVertex(position[0], position[1], position[2]);
    }

    size_t indices[3] = {0, 0, 0};
    for (int i = 0; i < fc; ++i) {
        if (!hull->GetHullFace(i, indices)) {
            return {};
        }
        mesh->AddTriangle(
            Surface::Vertex(indices[0]), Surface::Vertex(indices[1]), Surface::Vertex(indices[2]));
    }

    return mesh;
}

}
