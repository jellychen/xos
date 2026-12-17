/**
 * @file surface-mesh-to-voxel.cc
 * @brief Surface mesh to voxel for model conversion.
 */

#include "surface-mesh.h"

#include "voxels/voxels-builder.h"
#include "surface/mesh.h"
#include "voxels/voxels.h"

namespace XOS::TS::Convert {

/**
 * @brief Samples a narrow-band signed distance field from the surface.
 * @param mesh Surface mesh borrowed for the operation.
 * @param voxelSize World-space length of one voxel edge.
 * @param band Half-width of the narrow band in voxels.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Voxels>
SurfaceMesh::ToVoxel(const Surface::Mesh* mesh, float voxelSize, float band) {
    if (!mesh || 0 == mesh->FacesCount() || band <= 0 || voxelSize <= 0) {
        return {};
    }

    VoxelsBuilder builder;

    std::vector<int> vertexIndex;
    vertexIndex.resize(mesh->VerticesSize(), -1);

    int offset = 0;
    for (const auto& v : mesh->Vertices()) {
        if (!mesh->IsValid(v) || mesh->IsDeleted(v)) {
            continue;
        }

        if (mesh->IsIsolated(v)) {
            continue;
        }

        builder.AddVertex(Surface::ToGLM(mesh->GetPosition(v)));
        vertexIndex[v.Index()] = offset++;
    }

    std::vector<int> faceIndices;
    for (const auto& f : mesh->Faces()) {
        if (!mesh->IsValid(f) || mesh->IsDeleted(f)) {
            continue;
        }

        faceIndices.clear();
        for (const auto& v : mesh->Vertices(f)) {
            faceIndices.emplace_back(vertexIndex[v.Index()]);
        }

        builder.AddFace(faceIndices);
    }

    /*
     * Build the voxel.
     */
    return std::make_shared<Voxels>(builder.Build(voxelSize, band));
}

}
