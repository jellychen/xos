/**
 * @file edges.cc
 * @brief Edges for polygon soup.
 */

#include "edges.h"

#include "soup/soup-face-iterator.h"
#include "soup/soup-stitched-edges.h"

namespace XOS::TS {

/**
 * @brief Computes the update result for polygon soup.
 * @param soup Polygon soup borrowed for the operation.
 * @return True if the requested operation succeeds.
 */
bool SoupRenderableProcessorEdges::Update(const Soup* soup) {
    points_.clear();
    if (!soup || soup->Empty()) {
        return true;
    }

    SoupFaceIterator  iter(soup);
    SoupStitchedEdges edges;
    while (true) {
        auto indices = iter.GetVerticesIndicesBuffer();
        auto count   = iter.GetVerticesCount();
        for (size_t i = 0; i < count; ++i) {
            size_t j = (i + 1) % count;
            edges.Add(indices[i], indices[j]);
        }

        if (!iter.Next()) {
            break;
        }
    }

    if (edges.Empty()) {
        return true;
    }

    points_.reserve(edges.Count() * 2);

    const auto& vertices = soup->Vertices();

    for (const auto& item : edges.Edges()) {
        const auto a = item.a_;
        const auto b = item.b_;
        points_.emplace_back(vertices.At(a));
        points_.emplace_back(vertices.At(b));
    }

    return true;
}

}
