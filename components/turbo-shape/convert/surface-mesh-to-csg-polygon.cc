/**
 * @file surface-mesh-to-csg-polygon.cc
 * @brief Surface mesh to csg polygon for model conversion.
 */

#include "surface-mesh.h"

#include "boolean/csg-polygon-builder.h"
#include "boolean/csg-polygon.h"
#include "surface/mesh.h"

namespace XOS::TS::Convert {

/**
 * @brief Builds the polygon representation used by the boolean evaluator.
 * @param mesh Surface mesh borrowed for the operation.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<CsgPolygon> SurfaceMesh::ToCsgPolygon(const Surface::Mesh* mesh) {
    if (!mesh || 0 == mesh->FacesCount()) {
        return {};
    }

    CsgPolygonBuilder builder;

    std::vector<int> vertexIndex;
    vertexIndex.resize(mesh->VerticesSize(), -1);

    /*
     * Offset for the index.
     */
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
     * Build the CsgPolygon and return it.
     */
    return builder.Build();
}

}
