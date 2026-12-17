/**
 * @file subdivision-simple-coplanar.cc
 * @brief Subdivision simple coplanar for polygon soup.
 */

#include "subdivision-simple-coplanar.h"

#include "subdivision-input.h"
#include "soup/span/x-item.h"
#include "soup/span/x-item-container.h"
#include "soup/span/x-item-scaleable-container.h"
#include "soup/span/x-misc.h"
#include "soup/soup.h"
#include "soup/edge.h"
#include "soup/edge-container.h"

namespace XOS::TS {

/**
 * @brief Performs the once.
 * @param soup Polygon soup borrowed for the operation.
 * @param result Destination for the result.
 * @return True on success, false if the input or operation is invalid.
 */
bool SoupSubdivisionSimpleCoplanar::PerformOnce(Soup* soup, Soup* result) {
    return Perform(soup, result, 1);
}

/**
 * @brief Builds coplanar quads without publishing incomplete buffers.
 * @param soup Validated source.
 * @param result Empty private child.
 * @return True after building all control faces.
 */
bool SoupSubdivisionSimpleCoplanar::Split(Soup* soup, Soup* result) {
    const auto& soupVertices           = soup->Vertices();
    const auto& soupFacesVerticesStart = soup->FacesVerticesStart();
    const auto& soupFacesVerticesCount = soup->FacesVerticesCount();
    const auto& soupFacesIndices       = soup->FacesIndices();
    bool        hasFacesVerticesStart  = !soupFacesVerticesStart.Empty();

    const auto facesCount = soupFacesVerticesCount.Count();
    assert(facesCount > 0);

    Span::XScaleableContainer<Span::Vec3F32> vertices;
    Span::XScaleableContainer<uint32_t>      facesIndices;
    Span::XScaleableContainer<uint32_t>      facesVerticesStart;
    Span::XScaleableContainer<uint32_t>      facesVerticesCount;

    vertices.Push(soupVertices.Data(), soupVertices.Count());

    std::vector<uint32_t> facesCenterIndices;
    facesCenterIndices.resize(facesCount);

    size_t offset = 0;
    for (size_t i = 0; i < facesCount; ++i) {
        size_t count = soupFacesVerticesCount[i];

        if (hasFacesVerticesStart) {
            offset = soupFacesVerticesStart[i];
        }

        if (count >= 3) {
            glm::vec3 center(0, 0, 0);
            for (size_t j = 0; j < count; ++j) {
                center += soupVertices[soupFacesIndices[offset + j]];
            }
            center *= (1.0f / count);

            auto index = vertices.Count();
            vertices.Push();
            vertices.Back() = center;

            facesCenterIndices[i] = index;
        }

        if (!hasFacesVerticesStart) {
            offset += count;
        }
    }

    SoupEdgeContainer edgeContainer;
    edgeContainer.Statistics(soup, true);

    size_t      edgesCount = edgeContainer.Count();
    const auto& edges      = edgeContainer.Edges();
    assert(edgesCount > 0 && !edges.empty());

    std::vector<uint32_t> edgesCenter;
    edgesCenter.resize(edgesCount);

    for (size_t i = 0; i < edgesCount; ++i) {
        const auto& e = edges[i];
        const auto& a = e.a_;
        const auto& b = e.b_;

        const auto& pa     = soupVertices[a];
        const auto& pb     = soupVertices[b];
        auto        center = (pa + pb) * 0.5f;

        auto index = vertices.Count();
        vertices.Push();
        vertices.Back() = center;

        edgesCenter[i] = index;
    }

    offset = 0;
    for (size_t i = 0; i < facesCount; ++i) {
        size_t count = soupFacesVerticesCount[i];

        if (hasFacesVerticesStart) {
            offset = soupFacesVerticesStart[i];
        }

        if (count >= 3) {
            auto centerIndex = facesCenterIndices[i];

            for (int j = 0; j < count; ++j) {
                uint32_t a = soupFacesIndices[offset + j];
                uint32_t b = soupFacesIndices[offset + (j + 1) % count];
                uint32_t c = soupFacesIndices[offset + (j + 2) % count];

                int cAb = edgeContainer.Find(a, b, true);
                int cBc = edgeContainer.Find(b, c, true);
                assert(cAb >= 0 && cBc >= 0);
                uint32_t c0 = edgesCenter[cAb];
                uint32_t c1 = edgesCenter[cBc];

                facesVerticesStart.Push(facesIndices.Count());
                facesIndices.Push(c0);
                facesIndices.Push(b);
                facesIndices.Push(c1);
                facesIndices.Push(centerIndex);
                facesVerticesCount.Push(4);
            }
        }

        if (!hasFacesVerticesStart) {
            offset += count;
        }
    }

    Span::TransferOwnership(vertices, result->vertices_);
    Span::TransferOwnership(facesIndices, result->faces_indices_);
    Span::TransferOwnership(facesVerticesStart, result->faces_vertices_start_);
    Span::TransferOwnership(facesVerticesCount, result->faces_vertices_count_);

    return true;
}

/**
 * @brief Computes the perform result for polygon soup.
 * @param soup Polygon soup borrowed for the operation.
 * @param result Destination for the result.
 * @param level Refinement or hierarchy level.
 * @return True on success, false if the input or operation is invalid.
 */
bool SoupSubdivisionSimpleCoplanar::Perform(Soup* soup, Soup* result, int level) {
    return soup &&
           Perform(
               soup, result, level, {soup->VerticesUv().View(), soup->FacesVerticesUv().View()});
}

/**
 * @brief Transfers UVs to every level while leaving source and destination intact on failure.
 * @param soup Original control mesh.
 * @param result Destination, possibly the source.
 * @param level Positive number of refinements.
 * @param uv Borrowed control coordinates.
 * @return True after the final manifold check.
 */
bool SoupSubdivisionSimpleCoplanar::Perform(
    Soup*                soup,
    Soup*                result,
    int                  level,
    const SubdivisionUV& uv) {
    if (!soup || !result || level < 1 || !soup->IsManifoldSurface()) {
        return false;
    }
    Soup current;
    for (int i = 0; i < level; ++i) {
        auto*               source = i == 0 ? soup : &current;
        const SubdivisionUV controls =
            i == 0 ? uv
                   : SubdivisionUV{source->VerticesUv().View(), source->FacesVerticesUv().View()};
        Detail::SubdivisionInput input;
        Soup                     child;
        if (!input.Build(*source, controls, level - i) || !Split(source, &child) ||
            !child.IsManifoldSurface()) {
            return false;
        }
        input.TransferCoplanar(*source, child);
        current = std::move(child);
    }
    *result = std::move(current);
    return true;
}

}
