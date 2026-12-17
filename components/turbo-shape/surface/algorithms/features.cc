/**
 * @file features.cc
 * @brief Features for halfedge mesh.
 */

#include "features.h"

#include "normals.h"

namespace XOS::TS::Surface {

/**
 * @brief Detects the features.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param angle Rotation or opening angle in radians.
 * @return Detect features.
 */
size_t DetectFeatures(Mesh& mesh, Scalar angle) {
    auto         vfeature      = mesh.EnsureVertexProperty("v:feature", false);
    auto         efeature      = mesh.EnsureEdgeProperty("e:feature", false);
    const Scalar featureCosine = cos(angle / 180.0 * M_PI);
    size_t       nEdges        = 0;
    for (auto e : mesh.Edges()) {
        if (!mesh.IsBoundary(e)) {
            const auto f0 = mesh.GetFace(mesh.GetHalfedge(e, 0));
            const auto f1 = mesh.GetFace(mesh.GetHalfedge(e, 1));

            const Normal n0 = FaceNormal(mesh, f0);
            const Normal n1 = FaceNormal(mesh, f1);

            if (Dot(n0, n1) < featureCosine) {
                efeature.Set(e, true);

                vfeature.Set(mesh.GetVertex(e, 0), true);

                vfeature.Set(mesh.GetVertex(e, 1), true);

                nEdges++;
            }
        }
    }

    return nEdges;
}

/**
 * @brief Detects the boundary.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @return Detect boundary.
 */
size_t DetectBoundary(Mesh& mesh) {
    auto vfeature = mesh.EnsureVertexProperty("v:feature", false);
    auto efeature = mesh.EnsureEdgeProperty("e:feature", false);
    for (auto v : mesh.Vertices()) {
        if (mesh.IsBoundary(v)) {
            vfeature.Set(v, true);
        }
    }

    size_t nEdges = 0;
    for (auto e : mesh.Edges()) {
        if (mesh.IsBoundary(e)) {
            efeature.Set(e, true);

            nEdges++;
        }
    }

    return nEdges;
}

/**
 * @brief Clears the features.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void ClearFeatures(Mesh& mesh) {
    auto vfeature = mesh.EnsureVertexProperty("v:feature", false);
    auto efeature = mesh.EnsureEdgeProperty("e:feature", false);
    for (auto v : mesh.Vertices()) {
        vfeature.Set(v, false);
    }

    for (auto e : mesh.Edges()) {
        efeature.Set(e, false);
    }
}

}
