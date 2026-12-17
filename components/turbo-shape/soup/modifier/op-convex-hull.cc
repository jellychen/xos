/**
 * @file op-convex-hull.cc
 * @brief Op convex hull for polygon soup.
 */

#include "op.h"

#include "soup/soup.h"
#include "soup/soup-creator.h"
#include "bvh/convex-hull.h"

namespace XOS::TS {

/**
 * @brief Builds the convex hull.
 * @param soup Polygon soup borrowed for the operation.
 * @return True on success, false if the input or operation is invalid.
 */
bool SoupOP::BuildConvexHull(Soup* soup) const {
    if (!soup || soup == soup_ || !soup_ || soup_->Empty()) {
        return false;
    }

    soup->Clear();

    const auto& vertices              = soup_->vertices_;
    const auto& facesVerticesStart    = soup_->faces_vertices_start_;
    const auto& facesVerticesCount    = soup_->faces_vertices_count_;
    const auto& facesIndices          = soup_->faces_indices_;
    bool        hasFacesVerticesStart = !facesVerticesStart.Empty();
    const auto  verticesCount         = vertices.Count();
    assert(verticesCount > 0);
    const auto facesCount = facesVerticesCount.Count();
    assert(facesCount > 0);

    std::vector<bool> verticesOnFace;
    verticesOnFace.resize(vertices.Count(), false);

    size_t offset = 0;
    for (size_t i = 0; i < facesCount; ++i) {
        auto count = facesVerticesCount[i];
        if (hasFacesVerticesStart) {
            offset = facesVerticesStart[i];
        }

        for (size_t j = 0; j < count; ++j) {
            verticesOnFace[facesIndices[offset + j]] = true;
        }

        if (!hasFacesVerticesStart) {
            offset += count;
        }
    }

    XOS::TS::ConvexHull hull;
    for (size_t i = 0; i < verticesCount; ++i) {
        if (!verticesOnFace[i]) {
            continue;
        }
        hull.AddPoint(vertices[i]);
    }

    if (!hull.Calc()) {
        return false;
    }

    SoupCreator creator;
    for (size_t i = 0; i < hull.GetHullVerticesCount(); ++i) {
        float position[3] = {0, 0, 0};
        if (!hull.GetHullVertex(i, position)) {
            return false;
        }
        creator.AddVertex(position[0], position[1], position[2]);
    }

    for (size_t i = 0; i < hull.GetHullFacesCount(); ++i) {
        size_t indices[3] = {0, 0, 0};
        if (!hull.GetHullFace(i, indices)) {
            return false;
        }
        creator.AddTriangle(indices[0], indices[1], indices[2]);
    }

    creator.Build(soup);

    return true;
}

/**
 * @brief Retrieves the convex hull of the soup operation.
 * @return Shared ownership of the resulting soup.
 */
std::shared_ptr<Soup> SoupOP::ConvexHull() const {
    if (!soup_ || soup_->Empty()) {
        return {};
    }

    auto hull = std::make_shared<Soup>();
    if (!BuildConvexHull(hull.get())) {
        return {};
    }

    return hull;
}

}
