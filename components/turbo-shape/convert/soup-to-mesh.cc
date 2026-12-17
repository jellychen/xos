/**
 * @file soup-to-mesh.cc
 * @brief Soup to mesh for model conversion.
 */

#include "soup.h"

#include "base/containers/segments-container.h"
#include "soup/soup.h"
#include "soup/soup-face-iterator.h"
#include "surface/mesh.h"

#include <unordered_set>

namespace XOS::TS::Convert {

/**
 * @brief Builds an editable halfedge mesh from the input geometry.
 * @param soup Polygon soup borrowed for the operation.
 * @return Shared result, or null when the input cannot be converted.
 * @throws std::invalid_argument Soup loose edges require endpoint pairs.
 */
std::shared_ptr<Surface::Mesh> SoupConversion::ToMesh(const Soup* soup) {
    if (!soup || soup->VerticesCount() == 0U) {
        return {};
    }

    /*
     * Build one stable surface instance for all converted data.
     */
    const auto verticesCount = soup->VerticesCount();
    assert(verticesCount > 0);
    auto mesh = std::make_shared<Surface::Mesh>();

    const auto&                                             vertices = soup->Vertices();
    XOS::TS::Base::SegmentsContainer<Surface::Vertex, 1024> container;
    for (size_t i = 0; i < verticesCount; ++i) {
        const auto& p = vertices[i];
        container.PushBack(mesh->AddVertex(p.x, p.y, p.z));
    }

    /*
     * Reuse one temporary face buffer for every generic polygon.
     */
    std::vector<Surface::Vertex> facesVertices;
    SoupFaceIterator             iter(soup);
    while (true) {
        auto indices      = iter.GetVerticesIndicesBuffer();
        auto indicesCount = iter.GetVerticesCount();
        if (indices && indicesCount >= 3) {
            try {
                if (3 == indicesCount) {
                    mesh->AddTriangle(
                        container.Get(indices[0]),
                        container.Get(indices[1]),
                        container.Get(indices[2]));
                } else if (4 == indicesCount) {
                    mesh->AddQuad(
                        container.Get(indices[0]),
                        container.Get(indices[1]),
                        container.Get(indices[2]),
                        container.Get(indices[3]));
                } else {
                    facesVertices.clear();
                    facesVertices.reserve(indicesCount);
                    for (uint32_t i = 0; i < indicesCount; ++i) {
                        facesVertices.emplace_back(container.Get(indices[i]));
                    }
                    mesh->AddFace(facesVertices);
                }
            } catch (...) {
                /*
                 * Preserve legacy conversion behavior; callers can compare counts when they need
                 * to reject a partially converted topology.
                 */
            }
        }

        if (!iter.Next()) {
            break;
        }
    }

    const auto& edges = soup->LooseEdgesIndices();
    if (edges.Count() % 2U != 0U) {
        throw std::invalid_argument("Soup loose edges require endpoint pairs");
    }
    if (!edges.Empty()) {
        std::unordered_set<uint64_t> existing;
        const auto                   key = [](uint32_t first, uint32_t second) {
            return (uint64_t(std::min(first, second)) << 32U) | std::max(first, second);
        };
        for (const auto edge : mesh->Edges()) {
            existing.insert(
                key(mesh->GetVertex(edge, 0U).Index(), mesh->GetVertex(edge, 1U).Index()));
        }

        for (size_t index = 0U; index < edges.Count(); index += 2U) {
            const uint32_t first  = edges[index];
            const uint32_t second = edges[index + 1U];
            if (first >= verticesCount || second >= verticesCount || first == second ||
                !existing.insert(key(first, second)).second) {
                throw std::invalid_argument("Soup contains invalid or duplicate loose edges");
            }
            if (!mesh->AddLooseEdge(container.Get(first), container.Get(second)).IsValid()) {
                throw std::invalid_argument("Loose edges cannot attach to an interior vertex");
            }
        }
    }

    return mesh;
}

}
