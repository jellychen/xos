/**
 * @file surface-mesh-to-bvh.cc
 * @brief Surface mesh to bvh for model conversion.
 */

#include "surface-mesh.h"

#include "surface/algorithms/triangularization.h"
#include "bvh/bvh.h"
#include "surface/mesh.h"

namespace XOS::TS::Convert {

/**
 * @brief Builds a spatial index over the input geometry.
 * @param mesh Surface mesh borrowed for the operation.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Bvh> SurfaceMesh::ToBvh(const Surface::Mesh* mesh) {
    if (!mesh || 0 == mesh->FacesCount()) {
        return {};
    }

    Surface::Mesh newMesh;
    newMesh.assign(*mesh);
    Surface::Triangulate(newMesh);

    std::vector<int> vertexIndex;
    vertexIndex.resize(newMesh.VerticesSize(), -1);

    int offset = 0;
    for (const auto& v : newMesh.Vertices()) {
        if (!newMesh.IsValid(v) || newMesh.IsDeleted(v)) {
            continue;
        }

        if (newMesh.IsIsolated(v)) {
            continue;
        }

        vertexIndex[v.Index()] = offset++;
    }

    auto bvh = std::make_shared<Bvh>();
    bvh->BeginBuild();
    bvh->ConstructVertexCount(0, offset);
    bvh->ConstructTriangleCount(0, newMesh.FacesCount());

    int vertexOffset = 0;
    for (const auto& v : newMesh.Vertices()) {
        if (!newMesh.IsValid(v) || newMesh.IsDeleted(v)) {
            continue;
        }

        if (newMesh.IsIsolated(v)) {
            continue;
        }

        auto position = Surface::ToGLM(newMesh.GetPosition(v));
        bvh->SetVertex(0, vertexOffset, position);
        vertexOffset++;
    }

    int faceOffset = 0;
    for (const auto& f : newMesh.Faces()) {
        if (!newMesh.IsValid(f) || newMesh.IsDeleted(f)) {
            continue;
        }

        int indices[3] = {0, 0, 0};
        int offset     = 0;
        for (const auto& v : newMesh.Vertices(f)) {
            indices[offset++] = vertexIndex[v.Index()];
        }
        bvh->SetTriangle(0, faceOffset, indices);
        faceOffset++;
    }

    bvh->Commit();

    return bvh;
}

}
