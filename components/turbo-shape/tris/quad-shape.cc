/**
 * @file quad-shape.cc
 * @brief Subdivides a piecewise-linear surface without smoothing or moving its original vertices.
 */

#include "quad-resample.h"

#include "soup/soup.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {

/**
 * @brief Builds three convex quads inside each source triangle.
 * @param original Oriented input with a reverse halfedge on every side.
 * @param bound Maximum continuous displacement including midpoint and centroid rounding.
 * @return A fully welded candidate for the standard topology and geometry audit.
 */
std::shared_ptr<Soup> PreserveTriangles(const Field& original, double& bound) {
    const auto   count = original.corners_.size();
    const size_t size  = original.points_.size() + count / 2 + count / 3;
    if (!count || count >= UINT32_MAX / 4 || size >= UINT32_MAX || original.twin_.size() != count) {
        return {};
    }

    auto output   = std::make_shared<Soup>(size, 0, 0, 0, 0, 4 * count, 0, count, 0);
    auto vertices = output->Vertices().View();
    auto ids      = output->FacesIndices().View();
    auto degrees  = output->FacesVerticesCount().View();
    std::fill(degrees.begin(), degrees.end(), 4u);
    double magnitude = 0;
    for (Index i = 0; i < original.points_.size(); ++i) {
        const auto& p = original.points_[i];
        vertices[i]   = glm::vec3(p);
        magnitude     = std::max({magnitude, std::abs(p.x), std::abs(p.y), std::abs(p.z)});
    }

    /*
     * Triangulating each ideal quad along either diagonal covers the
     * same subset of its source triangle. Barycentric interpolation
     * bounds every interior displacement by the largest corner error.
     * Reserve an additional margin for evaluating the averages in double.
     */
    bound             = 0;
    Index      next   = original.points_.size();
    const auto insert = [&](const Vec& p) {
        const Index index = next++;
        vertices[index]   = glm::vec3(p);
        bound             = std::max(bound, glm::length(Vec(vertices[index]) - p));
        return index;
    };
    const auto point = [&](Index e) { return original.points_[original.corners_[e]]; };
    for (Index e = 0; e < count; ++e) {
        const auto t = original.twin_[e];
        if (t == e || t >= count || original.twin_[t] != e) {
            return {};
        }
        if (e < t) {
            const auto midpoint = insert(.5 * (point(e) + point(t)));
            ids[4 * e + 1] = ids[4 * t + 1] = midpoint;
        }
    }
    for (Index f = 0; f < count; f += 3) {
        const auto center = insert((point(f) + point(f + 1) + point(f + 2)) / 3.);
        for (Index e = f; e < f + 3; ++e) {
            ids[4 * e]     = original.corners_[e];
            ids[4 * e + 2] = center;
            ids[4 * e + 3] = ids[4 * Next(Next(e)) + 1];
        }
    }
    bound = std::nextafter(
        bound + 16. * std::numeric_limits<double>::epsilon() * magnitude,
        std::numeric_limits<double>::infinity());
    return output;
}

}
