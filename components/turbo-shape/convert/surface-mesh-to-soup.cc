/**
 * @file surface-mesh-to-soup.cc
 * @brief Surface mesh to soup for model conversion.
 */

#include "surface-mesh.h"

#include "soup/soup-creator.h"
#include "soup/soup.h"
#include "surface/mesh.h"

namespace XOS::TS::Convert {

/**
 * @brief Exports positions and indexed polygon loops into a soup.
 * @param mesh Surface mesh borrowed for the operation.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Soup> SurfaceMesh::ToSoup(const Surface::Mesh* mesh) {
    if (!mesh || 0 == mesh->VerticesCount()) {
        return {};
    }

    SoupCreator creator;

    std::vector<uint32_t> vertexIndices;
    vertexIndices.resize(mesh->VerticesSize(), 0);

    for (const auto& v : mesh->Vertices()) {
        assert(mesh->IsValid(v) && !mesh->IsDeleted(v));
        const auto& p            = mesh->GetPosition(v);
        vertexIndices[v.Index()] = creator.AddVertex(p[0], p[1], p[2]);
    }

    std::vector<uint32_t> faceIndices;
    for (const auto& f : mesh->Faces()) {
        assert(mesh->IsValid(f) && !mesh->IsDeleted(f));
        faceIndices.clear();
        for (const auto& v : mesh->Vertices(f)) {
            faceIndices.emplace_back(vertexIndices[v.Index()]);
        }

        if (faceIndices.size() < 3) {
            continue;
        }
        creator.AddFace(faceIndices.data(), faceIndices.size());
    }

    auto soup = std::make_shared<Soup>();
    if (!creator.Build(soup.get())) {
        return {};
    }
    if (soup) {
        std::vector<uint32_t> looseEdges;
        for (const auto edge : mesh->Edges()) {
            if (mesh->IsBoundary(mesh->GetHalfedge(edge, 0U)) &&
                mesh->IsBoundary(mesh->GetHalfedge(edge, 1U))) {
                looseEdges.push_back(vertexIndices[mesh->GetVertex(edge, 0U).Index()]);
                looseEdges.push_back(vertexIndices[mesh->GetVertex(edge, 1U).Index()]);
            }
        }
        soup->LooseEdgesIndices().SetBuffer(
            looseEdges.data(), looseEdges.size() * sizeof(uint32_t), true);
    }

    return soup;
}

}
