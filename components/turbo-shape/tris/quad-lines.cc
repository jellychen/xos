/**
 * @file quad-lines.cc
 * @brief Computes the integer contour arrangement in each triangle and joins it across seams.
 */

#include "quad-lines.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <utility>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {
namespace {

/**
 * @brief Assigns a common spatial key to independently interpolated chart endpoints.
 * @param point Position on the resampled surface.
 * @return Three quantized model coordinates.
 */
GridLines::Address AddressOf(Vec point) {
    return {int64_t(point.x * 1.e5), int64_t(point.y * 1.e5), int64_t(point.z * 1.e5)};
}

/**
 * @brief Returns the undirected endpoints of a packed edge.
 * @param edge Increasing pair encoded in a 64-bit word.
 * @return Two graph node indices.
 */
std::array<Index, 2> Ends(uint64_t edge) {
    return {Index(edge >> 32), Index(edge)};
}
}

/**
 * @brief Restricts identical seam samples to a single graph vertex.
 * @param p Intersection in world coordinates.
 * @param face Triangle that supplied the sample.
 * @return Stable graph index.
 */
Index GridLines::Insert(Vec p, Index face) {
    const auto [it, fresh] = nodes_.try_emplace(AddressOf(p), Index(points_.size()));
    if (fresh) {
        points_.push_back(p);
        source_.push_back(face);
        degree_.push_back(0);
        adjacent_.push_back(0);
    }
    return it->second;
}

/**
 * @brief Preserves the first source triangle when both charts supply the same link.
 * @param a Start vertex.
 * @param b End vertex.
 * @param info Source triangle, axis and integer level.
 */
void GridLines::Connect(Index a, Index b, Label info) {
    if (a == b) {
        return;
    }
    info[3]                   = 0;
    const auto [it, inserted] = labels_.try_emplace(Key(a, b), info);
    it->second[3] |= a < b ? 1 : 2;
    if (inserted) {
        ++degree_[a];
        ++degree_[b];
        adjacent_[a] ^= b;
        adjacent_[b] ^= a;
    }
}

/**
 * @brief Intersects each triangle with the two coordinate families and splits at their crossings.
 * @return False for overflow, an unsolved chart or an empty graph.
 */
bool GridLines::Trace() {
    const auto& mesh = atlas_.mesh_;
    const auto& uv   = atlas_.uv_;
    if (uv.size() != mesh.corners_.size()) {
        return false;
    }

    /*
     * Keep spatial keys and lattice levels representable. Pathologically
     * stretched charts must not trigger unbounded enumeration.
     */
    for (auto p : mesh.points_) {
        if (!(std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)}) < 9.e13)) {
            return false;
        }
    }
    const auto count = mesh.normals_.size();
    nodes_.reserve(count);
    labels_.reserve(count);
    points_.reserve(count);
    source_.reserve(count);
    degree_.reserve(count);
    adjacent_.reserve(count);
    const auto interpolate = [](double a, double b, double t) {
        const double left = a * (1. - t), right = b * t;
        return left + right;
    };
    using Sample  = std::pair<Vec, double>;
    using Segment = std::pair<Sample, Sample>;
    for (Index f = 0; f < mesh.normals_.size(); ++f) {
        const auto point = [&](Index e) { return mesh.points_[mesh.corners_[e]]; };
        std::array<std::map<int, std::vector<Segment>>, 2> lines;
        std::array<std::map<int, double>, 2>               cuts;
        constexpr auto kEpsilon = std::numeric_limits<double>::epsilon();
        for (int axis = 0; axis < 2; ++axis) {
            std::map<int, std::vector<Sample>> hits;
            for (Index e = 3 * f; e < 3 * f + 3; ++e) {
                Index a = e, b = Next(e);
                if (uv[a][axis] > uv[b][axis]) {
                    std::swap(a, b);
                }
                const double low = uv[a][axis], high = uv[b][axis];
                if (!(low >= -1.e9 && high <= 1.e9 && high - low < 65536)) {
                    return false;
                }
                const Sample start{point(a), uv[a][1 - axis]}, end{point(b), uv[b][1 - axis]};
                const double x    = uv[e][axis];
                const bool   full = std::abs(x - int(x)) <= kEpsilon && high - low <= kEpsilon;
                if (full) {
                    cuts[axis][int(x)] = x;
                    lines[axis][int(x)].emplace_back(a == e ? start : end, a == e ? end : start);
                }
                if (low == high) {
                    continue;
                }

                /*
                 * A sample shared by two sides can be emitted twice at a corner.
                 * A collapsed segment contributes a point but no self edge.
                 */
                if (int(low) == int(high) && (low > 0) == (high > 0)) {
                    continue;
                }
                for (int level = int(std::ceil(low)); level <= high; ++level) {
                    const double t = (level - low) / (high - low);
                    if (full && (t <= kEpsilon || 1. - t <= kEpsilon)) {
                        continue;
                    }
                    cuts[axis].try_emplace(level, interpolate(low, high, t));
                    hits[level].emplace_back(
                        glm::mix(start.first, end.first, t),
                        interpolate(start.second, end.second, t));
                }
            }
            for (const auto& [level, ring] : hits) {
                for (size_t j = 0; j < ring.size(); ++j) {
                    lines[axis][level].emplace_back(ring[j], ring[(j + 1) % ring.size()]);
                }
            }
        }
        for (int axis = 0; axis < 2; ++axis) {
            const auto& other = cuts[1 - axis];
            for (const auto& [level, segments] : lines[axis]) {
                for (const auto& [first, last] : segments) {
                    const bool  ascending = first.second <= last.second;
                    auto        start     = ascending ? first : last;
                    const auto& end       = ascending ? last : first;
                    const Label info{int(f), axis, level, 0};
                    bool        split = false;
                    Index       prev  = 0;
                    for (const auto& [cut, position] : other) {
                        const auto span = end.second - start.second;
                        if (span <= kEpsilon || position < start.second || position > end.second) {
                            continue;
                        }
                        const auto fraction = (position - start.second) / span;
                        const auto p        = glm::mix(start.first, end.first, fraction);
                        if (!split) {
                            prev = Insert(ascending ? start.first : p, f);
                        }
                        const auto v = Insert(!split && !ascending ? start.first : p, f);
                        Connect(prev, v, info);
                        prev  = !split && !ascending ? prev : v;
                        start = {p, interpolate(start.second, end.second, fraction)};
                        split = true;
                    }
                    if (!split) {
                        prev = Insert(first.first, f);
                    }
                    const auto tail = Insert(split ? end.first : last.first, f);
                    Connect(prev, tail, info);
                    if (points_.size() >= UINT32_MAX - 65536) {
                        return false;
                    }
                }
            }
        }
    }
    return !labels_.empty();
}

/**
 * @brief Walks a missing branch through local contour intersections until it reaches a junction.
 * @return Number of cones with completed extensions.
 */
size_t GridLines::ContinueLines() {
    const auto& m    = atlas_.mesh_;
    const auto& fans = atlas_.fans_;

    /*
     * An endpoint needs only its one neighbor. At a degree-two sample
     * the incoming vertex cancels from the XOR, leaving the unique exit.
     * Branches stop the walk and need no separate adjacency sets here.
     *
     * Index the segments by their generating triangle. A ten-ring query
     * around one cone then touches only local samples, including new links.
     */
    std::vector<std::vector<uint64_t>> byFace(m.normals_.size());
    for (const auto& [edge, info] : labels_) {
        byFace[info[0]].push_back(edge);
    }
    std::vector<Index> seen(m.points_.size(), UINT32_MAX), visited(m.normals_.size(), UINT32_MAX);
    size_t             walked = 0;
    for (auto cone : atlas_.cones_) {
        const auto origin = m.points_[cone];
        auto       node   = nodes_.find(AddressOf(origin));
        if (node == nodes_.end() || degree_[node->second] != 1) {
            continue;
        }
        const auto    start = node->second, incoming = adjacent_[start];
        auto          prev = start, tail = incoming;
        const auto    seed   = labels_.at(Key(prev, tail));
        constexpr int kSteps = 32;
        for (int i = 0; i < kSteps && degree_[tail] == 2; ++i) {
            const auto next = adjacent_[tail] ^ prev;
            const auto info = labels_.at(Key(tail, next));
            if (seed[1] >= 0 && (info[1] != seed[1] || info[2] != seed[2])) {
                break;
            }
            prev = tail;
            tail = next;
        }
        Vec normal(0);
        for (auto e : fans[cone]) {
            normal += m.normals_[e / 3];
        }
        if (!(glm::length(normal) > 0)) {
            continue;
        }
        normal        = glm::normalize(normal);
        Vec direction = origin - points_[tail];
        direction -= glm::dot(direction, normal) * normal;
        if (!(glm::length(direction) > 0)) {
            continue;
        }
        direction = glm::normalize(direction);

        std::vector<uint64_t> edges;
        Ring                  queue{cone};
        seen[cone]  = cone;
        size_t head = 0;
        for (int depth = 0; depth < 10; ++depth) {
            const auto stop = queue.size();
            for (; head < stop; ++head) {
                for (auto e : fans[queue[head]]) {
                    const auto f = e / 3, v = m.corners_[Next(e)];
                    if (seen[v] != cone) {
                        seen[v] = cone;
                        queue.push_back(v);
                    }
                    if (visited[f] != cone) {
                        visited[f] = cone;
                        for (auto key : byFace[f]) {
                            if (labels_.contains(key)) {
                                edges.push_back(key);
                            }
                        }
                    }
                }
            }
        }
        if (edges.size() < 3) {
            continue;
        }
        std::sort(edges.begin(), edges.end());
        double mean = 0;
        for (auto key : edges) {
            const auto [a, b] = Ends(key);
            mean += glm::length(points_[a] - points_[b]);
        }
        mean /= edges.size();
        if (!(mean > 0)) {
            continue;
        }

        /*
         * Stage the entire path. No existing edge is split unless a
         * forward junction is reached within the bounded walk.
         */
        std::vector<std::pair<uint64_t, Vec>> path;
        Vec                                   p           = origin;
        Index                                 destination = UINT32_MAX;
        for (int step = 0; step < kSteps; ++step) {
            if (destination == UINT32_MAX) {
                double best = 12 * mean;
                for (auto key : edges) {
                    for (auto v : Ends(key)) {
                        if (v == start || v == incoming || degree_[v] <= 2) {
                            continue;
                        }
                        const auto d   = points_[v] - p;
                        const auto len = glm::length(d);
                        if (len > 0 && len < best &&
                            glm::dot(d, direction) >= .8660254037844386 * len) {
                            best        = len;
                            destination = v;
                        }
                    }
                }
            }
            double distance = std::numeric_limits<double>::max();
            if (destination != UINT32_MAX) {
                distance = glm::length(points_[destination] - p);
                if (!(distance > 0)) {
                    break;
                }
                direction = (points_[destination] - p) / distance;
            }

            /*
             * Intersect the forward ray and each transverse segment in
             * its own tangent plane. Ignore near-parallel coincidences.
             */
            uint64_t selected = 0;
            Vec      hit(0);
            for (auto key : edges) {
                const auto [a, b]  = Ends(key);
                const auto blocked = [&](Index v) {
                    return v == destination || v == start || v == incoming;
                };
                if (blocked(a) || blocked(b)) {
                    continue;
                }
                const auto   line = points_[b] - points_[a], delta = points_[a] - p;
                const double x = glm::dot(line, line), y = glm::dot(line, direction);
                if (!(y * y <= .81 * x && x > 0)) {
                    continue;
                }
                const double t = std::clamp(
                    (y * glm::dot(direction, delta) - glm::dot(delta, line)) / (x - y * y), 0., 1.);
                const Vec  q = points_[a] + line * t;
                const auto s = glm::dot(q - p, direction);
                if (s <= mean * .5 || s >= distance) {
                    continue;
                }
                const auto n   = m.normals_[labels_.at(key)[0]];
                const Vec  gap = q - p - direction * s;
                if (glm::length(gap - n * glm::dot(n, gap)) <= .5 * mean) {
                    distance = s;
                    hit      = q;
                    selected = key;
                }
            }
            if (!selected) {
                break;
            }
            path.emplace_back(selected, hit);
            p                  = hit;
            const auto n       = m.normals_[labels_.at(selected)[0]];
            const Vec  tangent = direction - n * glm::dot(direction, n);
            if (glm::length(tangent) > 0) {
                direction = glm::normalize(tangent);
            }
        }
        if (destination == UINT32_MAX) {
            continue;
        }
        prev            = start;
        const auto join = [&](Index v) {
            if (v != prev && !labels_.contains(Key(prev, v))) {
                Connect(prev, v, {int(source_[v]), -1, 0});
                byFace[source_[v]].push_back(Key(prev, v));
            }
            prev = v;
        };
        for (const auto& [key, point] : path) {
            if (!labels_.contains(key)) {
                continue;
            }
            const auto info  = labels_.at(key);
            const auto count = points_.size();
            const auto v     = Insert(point, Index(info[0]));
            if (v == count) {
                const auto [a, b] = Ends(key);
                labels_.erase(key);
                --degree_[a];
                --degree_[b];
                adjacent_[a] ^= b;
                adjacent_[b] ^= a;
                for (auto u : {a, b}) {
                    Connect(u, v, info);
                    byFace[info[0]].push_back(Key(u, v));
                }
            }
            join(v);
        }
        join(destination);
        ++walked;
    }
    return walked;
}
}
