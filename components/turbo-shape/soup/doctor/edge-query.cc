/**
 * @file edge-query.cc
 * @brief Counts incident source polygons before duplicate removal or fan separation.
 */

#include "doctor.h"

#include "polygon-map.h"

#include <algorithm>
#include <numeric>

namespace XOS::TS::SoupDoctor {
namespace {

/**
 * @brief Sorts the original directed sides by their undirected keys, preserving the winding.
 * @param soup Original packed or padded polygon stream.
 * @param nonManifold Optional selection of edges incident to three or more source faces.
 * @param open Optional selection of edges with a single incident face.
 * @return False if the input cannot be indexed unambiguously.
 */
bool SelectEdges(const Soup& soup, std::vector<Edge>* nonManifold, std::vector<Edge>* open) {
    if (nonManifold) {
        nonManifold->clear();
    }
    if (open) {
        open->clear();
    }

    /*
     * Read only the source layout. Building the repair map here would remove repeated
     * faces, split pinches and lose the incidence counts the user wants to select.
     */
    Detail::PolygonMap layout;
    if (nonManifold == open || !layout.ReadLayout(soup)) {
        return false;
    }
    const auto sizes   = soup.FacesVerticesCount().View();
    const auto starts  = soup.FacesVerticesStart().View();
    const auto indices = soup.FacesIndices().View();

    /*
     * A repeated vertex within a ring makes a side count ambiguous. Reject that ring
     * before publishing either selection. Ignore unused slots between padded faces.
     */
    std::vector<uint32_t> lastFace(soup.VerticesCount(), UINT32_MAX);
    std::vector<Edge>     sides;
    const auto            corners =
        starts.empty() ? indices.size() : std::accumulate(sizes.begin(), sizes.end(), size_t{0});
    sides.reserve(corners);
    uint32_t end = 0;
    for (uint32_t face = 0; face < sizes.size(); ++face) {
        if (sizes[face] < 3) {
            return false;
        }
        const auto first = starts.empty() ? end : starts[face];
        end              = first + sizes[face];
        auto previous    = indices[end - 1];
        for (auto slot = first; slot < end; ++slot) {
            const auto vertex = indices[slot];
            if (vertex >= lastFace.size() || lastFace[vertex] == face) {
                return false;
            }
            lastFace[vertex] = face;
            sides.push_back({previous, vertex});
            previous = vertex;
        }
    }

    /*
     * Use both endpoint ids as a lossless key. Only a singleton needs its original
     * direction, so no stable sort or extra face-to-half-edge map is necessary.
     */
    const auto key = [](const Edge& side) {
        return (uint64_t(std::min(side[0], side[1])) << 32) | std::max(side[0], side[1]);
    };
    std::ranges::sort(sides, {}, key);
    for (size_t first = 0, next = 0; first < sides.size(); first = next) {
        const auto edge = key(sides[first]);
        next            = first + 1;
        while (next < sides.size() && key(sides[next]) == edge) {
            ++next;
        }

        if (open && next == first + 1) {
            open->push_back(sides[first]);
        } else if (nonManifold && next > first + 2) {
            nonManifold->push_back({uint32_t(edge >> 32), uint32_t(edge)});
        }
    }
    return true;
}

}

/**
 * @brief Finds edges shared by more than two source polygons, counting duplicate faces.
 * @param soup Original polygons with distinct vertex ids within each ring.
 * @param edges Replaced with unique, sorted pairs of increasing vertex ids.
 * @return True for a complete scan. Invalid rings clear the output and return false.
 */
bool FindNonManifoldEdges(const Soup& soup, std::vector<Edge>& edges) {
    return SelectEdges(soup, &edges, nullptr);
}

/**
 * @brief Finds the oriented boundary half-edges incident to exactly one source polygon.
 * @param soup Original polygons with distinct vertex ids within each ring.
 * @param edges Replaced with endpoint ids in source winding, sorted by undirected edge.
 * @return True for a complete scan. Invalid rings clear the output and return false.
 */
bool FindOpenEdges(const Soup& soup, std::vector<Edge>& edges) {
    return SelectEdges(soup, nullptr, &edges);
}

/**
 * @brief Collects both edge selections in a single pass over the unmodified polygons.
 * @param soup Original polygons with distinct vertex ids within each ring.
 * @param nonManifold Edges with more than two incident faces, in increasing endpoint order.
 * @param open Directed edges with one incident face, separate from nonManifold.
 * @return False with empty selections for aliased outputs or invalid input.
 */
bool FindEdgeDefects(const Soup& soup, std::vector<Edge>& nonManifold, std::vector<Edge>& open) {
    return SelectEdges(soup, &nonManifold, &open);
}

}
