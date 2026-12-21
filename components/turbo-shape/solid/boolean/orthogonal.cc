/**
 * @file orthogonal.cc
 * @brief Sweeps exact orthogonal material without a dense two-dimensional grid.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "overlay.h"
#include "solid/split/contours.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>
#include <utility>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Sweeps orthogonal spans in the first sketch frame, batching equal coordinates.
 * @param sections Validated input loops with normalized winding.
 * @param epsilon Shared spatial uncertainty.
 * @param faces Receives normalized planar components on success.
 * @return No value to fall back to general overlay, false on an invalid material boundary.
 */
std::optional<bool> Overlay::UniteOrthogonal(
    std::span<const Section> sections,
    double                   epsilon,
    std::vector<PlanarFace>& faces) {
    const auto&                        base = sections.front();
    std::array<std::vector<double>, 2> coordinates;
    std::vector<glm::dvec2>            offsets;
    offsets.reserve(sections.size());

    /*
     * Preserve exact axis alignment. Nearby but distinct sweep stations
     * require the full planar overlay and its spatial node checks.
     */
    for (const auto& s : sections) {
        if (s.frame_.du_ != base.frame_.du_ || s.frame_.dv_ != base.frame_.dv_) {
            return std::nullopt;
        }
        const auto delta = s.frame_.origin_ - base.frame_.origin_;
        if (!(std::abs(glm::dot(delta, base.normal_)) <= epsilon)) {
            return false;
        }
        const auto offset = offsets.emplace_back(
            glm::dot(delta, base.frame_.du_), glm::dot(delta, base.frame_.dv_));
        for (std::size_t j = 0; j < s.points_.size(); ++j) {
            const auto a = s.points_[j], b = s.points_[s.next_[j]];
            if (a.x != b.x && a.y != b.y) {
                return std::nullopt;
            }
            const auto point = a + offset;
            if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
                return false;
            }
            coordinates[0].push_back(point.x);
            coordinates[1].push_back(point.y);
        }
    }
    for (auto& values : coordinates) {
        std::sort(values.begin(), values.end());
        values.erase(std::unique(values.begin(), values.end()), values.end());
        for (std::size_t i = 1; i < values.size(); ++i) {
            if (values[i] - values[i - 1] <= epsilon) {
                return std::nullopt;
            }
        }
    }

    /*
     * An event holds a station and the two directed endpoints along it.
     * Changing the sweep axis swaps the sign convention for material on
     * the left. Process all coincident additions and removals together.
     */
    std::array<std::vector<glm::ivec3>, 2> events;
    const auto                             station = [&](glm::dvec2 p) {
        const auto index = [&](int axis) {
            const auto& v = coordinates[axis];
            return int(std::lower_bound(v.begin(), v.end(), p[axis]) - v.begin());
        };
        return glm::ivec2{index(0), index(1)};
    };
    std::vector<glm::ivec2> nodes;
    for (std::size_t i = 0; i < sections.size(); ++i) {
        const auto& s = sections[i];
        nodes.clear();
        for (const auto p : s.points_) {
            nodes.push_back(station(p + offsets[i]));
        }
        for (std::size_t j = 0; j < nodes.size(); ++j) {
            const auto a = nodes[j], b = nodes[s.next_[j]];
            if (a == b) {
                return false;
            }
            const int axis = a.x == b.x ? 0 : 1;
            events[axis].emplace_back(a[axis], a[1 - axis], b[1 - axis]);
        }
    }

    /*
     * Allocate only emitted corners. The two one-dimensional sweeps share
     * their indices so a point contact reaches the same incidence check
     * as a general contour.
     */
    std::unordered_map<std::uint64_t, unsigned> ids;
    const auto                                  vertex = [&](unsigned x, unsigned y) {
        const auto key = (std::uint64_t(x) << 32) | y;
        auto [it, inserted] = ids.try_emplace(key, unsigned(points_.size()));
        if (inserted) {
            points_.emplace_back(coordinates[0][x], coordinates[1][y], 0.);
        }
        return it->second;
    };
    for (int axis = 0; axis < 2; ++axis) {
        auto& list = events[axis];
        std::ranges::sort(list, {}, [](glm::ivec3 edge) { return edge.x; });
        const auto       size = coordinates[1 - axis].size();
        std::vector<int> depth(size), change(size);
        for (std::size_t i = 0; i < list.size();) {
            const auto line = list[i].x;
            int        low = int(size), high = 0;
            do {
                const auto edge = list[i++];
                const auto a = std::min(edge.y, edge.z), b = std::max(edge.y, edge.z);
                const int  sign = (edge.y < edge.z) == bool(axis) ? 1 : -1;
                change[a] += sign;
                change[b] -= sign;
                low  = std::min(low, a);
                high = std::max(high, b);
            } while (i < list.size() && list[i].x == line);

            /*
             * Emit a single span per continuous transition from zero to
             * positive winding or back. No seam survives in a filled strip.
             */
            int delta = 0, previous = 0, start = low;
            for (int k = low; k <= high; ++k) {
                delta += std::exchange(change[k], 0);
                const int before = depth[k];
                depth[k] += delta;
                if (depth[k] < 0) {
                    return false;
                }
                const int sign = int(depth[k] > 0) - int(before > 0);
                if (previous != sign) {
                    if (previous) {
                        if (forward_.size() >= kSpanLimit) {
                            return false;
                        }
                        const bool along = (previous > 0) == bool(axis);
                        const int  a = along ? start : k, b = along ? k : start;
                        const auto from = axis ? vertex(a, line) : vertex(line, a);
                        const auto to   = axis ? vertex(b, line) : vertex(line, b);
                        forward_.emplace_back(from, to);
                    }
                    previous = sign;
                    start    = k;
                }
            }
        }
        if (std::ranges::any_of(depth, [](int value) { return value != 0; })) {
            return false;
        }
    }
    return !forward_.empty() && Contours(points_).Trace(forward_, {}, {}, faces);
}

}
