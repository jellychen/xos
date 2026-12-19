/**
 * @file manifold.cc
 * @brief Audits oriented polygon incidence directly on the packed soup arrays.
 */

#include "soup.h"

#include "face-batches.h"
#include "tess/face-triangles.h"
#include "tessellation/quad-split.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace XOS::TS {

namespace {

/**
 * @brief Records one directed link in the polygon fan of its center vertex.
 */
struct Wedge {
    /**
     * @brief Preceding and following neighbors on the original oriented polygon.
     */
    uint32_t from_, to_;

    /**
     * @brief Previous corner around the same vertex in unsorted storage order.
     */
    uint32_t previous_;
};

/**
 * @brief Tests that a vertex link is a single simple path or cycle.
 * @param wedges All incident polygon corners grouped by linked lists.
 * @param first First corner of this fan.
 * @param next Scratch successor map, empty on entry and after success.
 * @param incoming Scratch predecessor flags shared by successive fans.
 * @param closed Reject open paths for a solid mesh.
 * @return True if each incident vertex is used once in a single consistently oriented fan.
 */
bool CheckFan(
    std::span<const Wedge> wedges,
    uint32_t               first,
    std::vector<uint32_t>& next,
    std::vector<uint8_t>&  incoming,
    bool                   closed) {
    if (first == UINT32_MAX) {
        return false;
    }
    size_t count = 0;
    for (auto i = first; i != UINT32_MAX; i = wedges[i].previous_) {
        const auto& edge = wedges[i];
        if (next[edge.from_] != UINT32_MAX || incoming[edge.to_]) {
            return false;
        }
        next[edge.from_]   = edge.to_;
        incoming[edge.to_] = 1;
        ++count;
    }

    /*
     * Two open starts imply a pinched boundary. A closed cycle plus an open
     * path is detected by the remaining incidence count after traversal.
     */
    uint32_t start = UINT32_MAX;
    for (auto i = first; i != UINT32_MAX; i = wedges[i].previous_) {
        const auto neighbor = wedges[i].from_;
        if (!incoming[neighbor]) {
            if (closed || start != UINT32_MAX) {
                return false;
            }
            start = neighbor;
        }
    }
    auto current = start == UINT32_MAX ? wedges[first].from_ : start;
    while (next[current] != UINT32_MAX) {
        const auto neighbor = next[current];
        next[current]       = UINT32_MAX;
        incoming[neighbor]  = 0;
        current             = neighbor;
        --count;
    }
    return count == 0;
}

}

/**
 * @brief Checks geometric validity, directed edge incidence and every vertex link.
 * @param requireClosed Reject surfaces with boundary.
 * @return True for a nonempty oriented manifold not explicitly marked as damaged.
 */
bool Soup::IsManifoldSurface(bool requireClosed) const {
    return CheckSurface(vertices_, requireClosed);
}

/**
 * @brief Copies proposed positions only after checking the complete surface.
 * @param positions Position buffer produced by the edit.
 * @return True when all candidate positions were committed.
 */
bool Soup::TryCommitPositions(const Span::XContainer<Span::Vec3F32>& positions) {
    if (positions.Count() != vertices_.Count() || !CheckSurface(positions, false)) {
        return false;
    }
    std::copy_n(positions.Data(), positions.Count(), vertices_.Data());
    vertices_normal_.Clear();
    faces_normal_.Clear();
    return true;
}

/**
 * @brief Checks each face and vertex fan with the proposed positions.
 * @param positions Position buffer in vertex order.
 * @param requireClosed Reject any open fan.
 * @return True if every ring and vertex link is valid.
 */
bool Soup::CheckSurface(const Span::XContainer<Span::Vec3F32>& positions, bool requireClosed)
    const {
    const auto          points  = positions.View();
    const auto          sizes   = faces_vertices_count_.View();
    const auto          starts  = faces_vertices_start_.View();
    const auto          indices = faces_indices_.View();
    Detail::FaceBatches layout;
    if (!manifold_ || !loose_edges_indices_.Empty() || points.empty() || sizes.empty() ||
        points.size() > indices.size() || indices.size() >= UINT32_MAX ||
        !layout.Build(sizes, starts, indices.size())) {
        return false;
    }

    std::vector<uint32_t> heads(points.size(), UINT32_MAX), stamps(points.size(), UINT32_MAX);
    std::vector<Wedge>    wedges;
    wedges.reserve(layout.Offset(layout.Count()));
    Detail::FaceTriangles validator;
    size_t                offset = 0;
    for (size_t face = 0; face < sizes.size(); ++face) {
        const auto count = sizes[face];
        const auto loop  = indices.subspan(starts.empty() ? offset : starts[face], count);
        glm::dvec3 origin(0.0), area(0.0), last(0.0);
        for (size_t i = 0; i < count; ++i) {
            const auto vertex = loop[i];
            if (vertex >= points.size() || stamps[vertex] == face) {
                return false;
            }
            stamps[vertex]      = static_cast<uint32_t>(face);
            const auto previous = loop[i == 0 ? count - 1 : i - 1];
            const auto next     = loop[i + 1 == count ? 0 : i + 1];
            if (previous >= points.size() || points[vertex] == points[previous]) {
                return false;
            }
            wedges.push_back({previous, next, heads[vertex]});
            heads[vertex] = static_cast<uint32_t>(wedges.size() - 1);

            /*
             * Translate before summation to retain small features far from the origin.
             */
            const glm::dvec3 point(points[vertex]);
            if (i == 0) {
                origin = point;
            }
            const auto delta = point - origin;
            area += glm::cross(last, delta);
            last = delta;
        }
        const double square = glm::dot(area, area);
        if (!(square > 0.0) || !std::isfinite(square)) {
            return false;
        }
        if (count == 4) {
            uint32_t split[6];
            if (Detail::SplitQuad(
                    points[loop[0]],
                    points[loop[1]],
                    points[loop[2]],
                    points[loop[3]],
                    loop.data(),
                    split) != 6) {
                return false;
            }
        } else if (count > 4) {
            /*
             * A crossing ring can still have nonzero signed area. Apply the
             * same projected simplicity check as the polygon triangulator.
             */
            if (!validator.Prepare(points, loop)) {
                return false;
            }
        }
        offset += count;
    }

    /*
     * Reuse the per-face stamp array for link traversal. Every index was checked above.
     */
    std::fill(stamps.begin(), stamps.end(), UINT32_MAX);
    std::vector<uint8_t> incoming(points.size());
    for (const auto first : heads) {
        if (!CheckFan(wedges, first, stamps, incoming, requireClosed)) {
            return false;
        }
    }
    return true;
}

}
