/**
 * @file contour.cc
 * @brief Recovers crossed polygon corners from unique neighboring boundary cycles.
 */

#include "repair.h"

#include "doctor.h"
#include "face-split.h"

#include <algorithm>

namespace XOS::TS::SoupDoctor::Detail {

/**
 * @brief Reorders crossed face rings only when all original neighbors prove one simple cycle.
 * @param soup Unmodified input with physical corner indices.
 * @param restored Private output with synchronized indices and UVs.
 * @param faces Receives the original ids of all recovered faces.
 * @return True when at least one complete perimeter has been recovered.
 */
bool RestoreContours(const Soup& soup, Soup& restored, std::vector<uint32_t>& faces) {
    std::vector<Edge> open, radial;
    if (!FindEdgeDefects(soup, radial, open) || open.size() < 4) {
        return false;
    }
    for (auto& edge : open) {
        if (edge[0] > edge[1]) {
            std::swap(edge[0], edge[1]);
        }
    }
    const auto key    = [](uint32_t a, uint32_t b) { return Edge{std::min(a, b), std::max(a, b)}; };
    const auto sizes  = soup.FacesVerticesCount().View();
    const auto starts = soup.FacesVerticesStart().View();
    const auto indices = soup.FacesIndices().View();
    const auto uv      = soup.FacesVerticesUv().View();
    const auto points  = soup.Vertices().View();
    /*
     * Edges are already sorted by their smaller endpoint. Reuse one inverse
     * corner table so a long damaged contour visits only incident edges.
     */
    Ring              slots(points.size(), UINT32_MAX);
    FaceSplit         clip;
    Ring              triangles, ordered, path;
    std::vector<Edge> sides;
    size_t            cursor = 0;
    for (uint32_t face = 0; face < sizes.size(); ++face) {
        const auto size  = sizes[face];
        const auto first = starts.empty() ? cursor : starts[face];
        const auto chart = uv.size() == indices.size() ? first : cursor;
        cursor += size;
        if (size < 4) {
            continue;
        }
        const auto ring = indices.subspan(first, size);
        clip.Split(points, ring, triangles);
        if (triangles.size() == 3 * (size - 2)) {
            continue;
        }

        /*
         * Remove this face conceptually. Every retained side must then have
         * exactly one neighbor. New sides must already be single-use edges.
         * Competing diagonals, branching rims and multiple cycles are refused.
         */
        sides.assign(size, Edge{UINT32_MAX, UINT32_MAX});
        bool       unique  = true;
        const auto connect = [&](uint32_t a, uint32_t b) {
            auto& pair = sides[a];
            if (pair[0] == UINT32_MAX) {
                pair[0] = b;
            } else if (pair[1] == UINT32_MAX) {
                pair[1] = b;
            } else {
                unique = false;
            }
        };
        for (uint32_t i = 0; i < size; ++i) {
            slots[ring[i]] = i;
        }
        const auto firstEndpoint = [](const Edge& edge) { return edge[0]; };
        for (uint32_t i = 0; i < size && unique; ++i) {
            const auto vertex = ring[i];
            const auto next   = (i + 1) % size;
            if (!std::ranges::binary_search(open, key(vertex, ring[next]))) {
                connect(i, next);
                connect(next, i);
            }
            for (auto edge : std::ranges::equal_range(radial, vertex, {}, firstEndpoint)) {
                if (slots[edge[1]] != UINT32_MAX) {
                    unique = false;
                    break;
                }
            }
            for (auto edge : std::ranges::equal_range(open, vertex, {}, firstEndpoint)) {
                const auto j = slots[edge[1]];
                if (j != UINT32_MAX && j != next && (j + 1) % size != i) {
                    connect(i, j);
                    connect(j, i);
                }
            }
        }
        for (auto vertex : ring) {
            slots[vertex] = UINT32_MAX;
        }
        if (!unique ||
            std::ranges::any_of(sides, [](const Edge& edge) { return edge[1] == UINT32_MAX; })) {
            continue;
        }
        ordered.clear();
        path.clear();
        uint32_t previous = UINT32_MAX, current = 0;
        do {
            path.push_back(current);
            ordered.push_back(ring[current]);
            const auto neighbors = sides[current];
            const auto next      = previous == UINT32_MAX
                                       ? std::min(neighbors[0], neighbors[1])
                                       : (neighbors[0] == previous ? neighbors[1] : neighbors[0]);
            previous             = current;
            current              = next;
        } while (current && path.size() < size);
        if (current || path.size() != size) {
            continue;
        }
        clip.Split(points, ordered, triangles);
        if (triangles.size() != 3 * (size - 2)) {
            continue;
        }
        if (faces.empty()) {
            restored = soup;
        }
        faces.push_back(face);
        for (size_t i = 0; i < size; ++i) {
            restored.FacesIndices()[first + i] = ordered[i];
            if (!uv.empty()) {
                restored.FacesVerticesUv()[chart + i] = uv[chart + path[i]];
            }
        }
    }
    return !faces.empty();
}

}
