/**
 * @file soup-to-csg-polygon.cc
 * @brief Soup to csg polygon for model conversion.
 */

#include "soup.h"

#include "boolean/csg-polygon-builder.h"
#include "soup/soup.h"
#include "soup/soup-face-iterator.h"

using namespace XOS::TS;

#include "boolean/csg-polygon.h"

namespace XOS::TS::Convert {

/**
 * @brief Builds the polygon representation used by the boolean evaluator.
 * @param soup Polygon soup borrowed for the operation.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<CsgPolygon> SoupConversion::ToCsgPolygon(const Soup* soup) {
    if (!soup || soup->Empty()) {
        return {};
    }

    /*
     * Accumulate the input into the existing CSG builder.
     */
    CsgPolygonBuilder builder;

    const Span::XContainer<Span::Vec3F32>& vertices = soup->Vertices();
    if (vertices.Empty()) {
        return {};
    }

    auto verticesCount = vertices.Count();
    assert(verticesCount > 0);
    for (size_t i = 0; i < verticesCount; ++i) {
        builder.AddVertex(vertices[i]);
    }

    SoupFaceIterator faceIterator(soup);
    if (faceIterator.Empty()) {
        return {};
    }

    while (true) {
        auto indices      = faceIterator.GetVerticesIndicesBuffer();
        auto indicesCount = faceIterator.GetVerticesCount();
        if (indices && indicesCount >= 3) {
            builder.AddFace(indices, indicesCount);
        }

        if (!faceIterator.Next()) {
            break;
        }
    }

    return builder.Build();
}

}
