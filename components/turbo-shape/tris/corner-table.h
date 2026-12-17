/**
 * @file corner-table.h
 * @brief Linear-time triangle corner grouping with no geometry-dependent welding.
 */

#ifndef TS_TRIS_CORNER_TABLE_H
#define TS_TRIS_CORNER_TABLE_H

#include "manifold-report.h"
#include "tris.h"

#include <algorithm>
#include <numeric>
#include <span>

namespace XOS::TS::Detail {

/**
 * @brief Advances one outgoing halfedge in a row of three triangle corners.
 * @param c Zero-based corner offset.
 * @return Next corner on the same face.
 */
inline uint32_t NextCorner(uint32_t c) noexcept {
    return c % 3 == 2 ? c - 2 : c + 1;
}

/**
 * @brief Groups directed sides by ordered endpoint keys without allocating per-edge objects.
 */
class CornerTable final {
public:

    /**
     * @brief Validates all triangles before using an index as a bucket or coordinate offset.
     * @param input Borrowed triangle mesh.
     * @param report Optional sink for invalid triangle rows.
     * @return True if all input coordinates and indices are usable.
     */
    bool Build(const Tris& input, TrisManifoldReport* report = nullptr) {
        const auto& points = input.Vertices();
        const auto  size   = input.IndicesCount() ? input.IndicesCount() : points.size();
        if (!size || size % 3 || size >= UINT32_MAX || points.empty() ||
            points.size() >= UINT32_MAX) {
            return false;
        }
        indices_   = input.Indices();
        bool valid = true;
        for (uint32_t c = 0; c < size; c += 3) {
            const auto a = Id(c), b = Id(c + 1), d = Id(c + 2);
            bool good = a < points.size() && b < points.size() && d < points.size() && a != b &&
                        a != d && b != d;
            if (good) {
                const glm::dvec3 p = points[a];
                const auto       normal =
                    glm::cross(glm::dvec3(points[b]) - p, glm::dvec3(points[d]) - p);
                const auto area = glm::dot(normal, normal);
                good            = area > 0 && std::isfinite(area);
            }
            if (!good) {
                if (!report) {
                    return false;
                }
                report->invalid_faces_.push_back(c / 3);
                valid = false;
            }
        }
        if (!valid) {
            return false;
        }

        /*
         * Two stable counting passes give a deterministic lexicographic
         * ordering in linear time. Empty source slots need no adjacency list.
         */
        order_.resize(size);
        std::vector<uint32_t> temporary(size), offset(points.size() + 1);
        std::iota(order_.begin(), order_.end(), 0u);
        for (int pass : {1, 0}) {
            std::fill(offset.begin(), offset.end(), 0);
            for (auto c : order_) {
                ++offset[Key(c)[pass] + 1];
            }
            std::partial_sum(offset.begin(), offset.end(), offset.begin());
            for (auto c : order_) {
                temporary[offset[Key(c)[pass]]++] = c;
            }
            order_.swap(temporary);
        }
        return true;
    }

    /**
     * @brief Exposes one complete incident side group at a time.
     * @param visit Callback returning false to stop the traversal.
     * @return True when all groups were accepted.
     */
    bool Groups(const auto& visit) const {
        for (size_t begin = 0; begin < order_.size();) {
            size_t     end = begin + 1;
            const auto key = Key(order_[begin]);
            while (end < order_.size() && Key(order_[end]) == key) {
                ++end;
            }
            if (!visit(std::span<const uint32_t>(order_).subspan(begin, end - begin))) {
                return false;
            }
            begin = end;
        }
        return true;
    }

    /**
     * @brief Looks up an explicit or implicit source vertex.
     * @param corner Triangle corner offset.
     * @return Source vertex index.
     */
    uint32_t Id(uint32_t corner) const noexcept {
        return indices_.empty() ? corner : indices_[corner];
    }

    /**
     * @brief Checks opposite orientation and excludes a doubled copy of the same triangle.
     * @param a First halfedge.
     * @param b Second halfedge of the same undirected edge.
     * @return True if the pair can belong to one oriented surface.
     */
    bool Opposed(uint32_t a, uint32_t b) const noexcept {
        return Id(a) == Id(NextCorner(b)) &&
               Id(NextCorner(NextCorner(a))) != Id(NextCorner(NextCorner(b)));
    }

    /**
     * @brief Returns the number of source corners.
     * @return Directed edge count.
     */
    size_t Size() const noexcept {
        return order_.size();
    }

    /**
     * @brief Computes an unordered geometric edge key using original vertex identities.
     * @param c Source halfedge.
     * @return Endpoints in increasing index order.
     */
    std::array<uint32_t, 2> Key(uint32_t c) const noexcept {
        const auto a = Id(c), b = Id(NextCorner(c));
        return {std::min(a, b), std::max(a, b)};
    }

private:

    /**
     * @brief Borrowed source connectivity and sorted corner offsets.
     */
    std::span<const uint32_t> indices_;
    std::vector<uint32_t>     order_;
};

}

#endif
