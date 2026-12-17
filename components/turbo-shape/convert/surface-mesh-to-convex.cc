/**
 * @file surface-mesh-to-convex.cc
 * @brief Surface mesh to convex for model conversion.
 */

#include "surface-mesh.h"

#include "bvh/convex-hull.h"
#include "surface/mesh.h"

namespace XOS::TS::Convert {

/**
 * @brief Constructs the convex hull of the input positions.
 * @param mesh Surface mesh borrowed for the operation.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<ConvexHull> SurfaceMesh::ToConvex(const Surface::Mesh* mesh) {
    if (!mesh || 0 == mesh->FacesCount()) {
        return {};
    }

    auto hull = std::make_shared<ConvexHull>();

    for (const auto& v : mesh->Vertices()) {
        if (!mesh->IsValid(v) || mesh->IsDeleted(v)) {
            continue;
        }
        hull->AddPoint(Surface::ToGLM(mesh->GetPosition(v)));
    }

    hull->Calc();

    return hull;
}

}
