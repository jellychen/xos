/**
 * @file face-triangles.cc
 * @brief Triangulates convex fans and concave boundaries in a dominant-axis projection.
 */

#include "face-triangles.h"

#include <algorithm>
#include <limits>
#include <unordered_map>
#include <cmath>
#include <numeric>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail {
namespace {

/**
 * @brief Computes the turn result for polygon soup.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 * @param c Third operand.
 * @return Signed double area.
 */
double Turn(glm::dvec2 a, glm::dvec2 b, glm::dvec2 c) {
    const auto u = b - a, v = c - a;
    return u.x * v.y - u.y * v.x;
}
}

/**
 * @brief Writes the completed geometry to the output adapter.
 * @param triangles Triangles in input order.
 * @param a First operand.
 * @param b Second operand.
 * @param c Third operand.
 */
void FaceTriangles::Emit(std::vector<uint32_t>& triangles, size_t a, size_t b, size_t c) const {
    if (clockwise_) {
        std::swap(b, c);
    }
    triangles.insert(
        triangles.end(), {projected_[a].vertex_, projected_[b].vertex_, projected_[c].vertex_});
}

/**
 * @brief Rejects crossings and touching nonadjacent segments in the dominant projection.
 * @return True for a simple boundary without retraced adjacent edges.
 */
bool FaceTriangles::IsSimple() const {
    const auto n = projected_.size();
    for (size_t i = 0; i < n; ++i) {
        const auto a = projected_[i].point_, b = projected_[(i + 1) % n].point_;
        const auto previous = projected_[(i + n - 1) % n].point_;
        if (a == b || (Turn(previous, a, b) == 0.0 && glm::dot(a - previous, b - a) < 0.0)) {
            return false;
        }
        for (size_t j = i + 2; j < n; ++j) {
            if (!i && j + 1 == n) {
                continue;
            }
            const auto c = projected_[j].point_, d = projected_[(j + 1) % n].point_;
            if (glm::any(glm::lessThan(glm::max(a, b), glm::min(c, d))) ||
                glm::any(glm::lessThan(glm::max(c, d), glm::min(a, b)))) {
                continue;
            }
            if (Turn(a, b, c) * Turn(a, b, d) <= 0.0 && Turn(c, d, a) * Turn(c, d, b) <= 0.0) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Clips the geometry to the specified domain.
 * @param triangles Triangles in input order.
 * @return True if the requested operation succeeds.
 */
bool FaceTriangles::Clip(std::vector<uint32_t>& triangles) {
    active_.resize(projected_.size());
    std::iota(active_.begin(), active_.end(), 0);
    size_t cursor = 0, rejected = 0;
    while (active_.size() > 3) {
        const auto n = active_.size();
        const auto i = active_[(cursor + n - 1) % n], j = active_[cursor],
                   k = active_[(cursor + 1) % n];
        const auto a = projected_[i].point_, b = projected_[j].point_, c = projected_[k].point_;
        bool       valid = Turn(a, b, c) > 0.0;
        if (valid) {
            for (auto other : active_) {
                if (other == i || other == j || other == k) {
                    continue;
                }
                const auto p = projected_[other].point_;
                if (Turn(a, b, p) >= 0.0 && Turn(b, c, p) >= 0.0 && Turn(c, a, p) >= 0.0) {
                    valid = false;
                    break;
                }
            }
        }
        if (valid) {
            Emit(triangles, i, j, k);
            active_.erase(active_.begin() + cursor);
            cursor %= active_.size();
            rejected = 0;
        } else if (++rejected >= n) {
            return false;
        } else {
            cursor = (cursor + 1) % n;
        }
    }
    if (!(Turn(
              projected_[active_[0]].point_,
              projected_[active_[1]].point_,
              projected_[active_[2]].point_) > 0.0)) {
        return false;
    }
    Emit(triangles, active_[0], active_[1], active_[2]);
    return true;
}

/**
 * @brief Validates the dominant projection and prepares a stable clipping ring.
 * @param points Source positions.
 * @param loop Verified source indices in input order.
 * @param checkBoundary Test projected edges only for validated conversion.
 * @return True for one finite, simple, nondegenerate face.
 */
bool FaceTriangles::Prepare(
    std::span<const glm::vec3> points,
    std::span<const uint32_t>  loop,
    bool                       checkBoundary) {
    if (loop.size() < 3) {
        return false;
    }
    const auto origin = points[loop.front()];
    glm::dvec3 sum(0);
    for (size_t i = 2; i < loop.size(); ++i) {
        sum += glm::cross(
            glm::dvec3(points[loop[i - 1]]) - glm::dvec3(origin),
            glm::dvec3(points[loop[i]]) - glm::dvec3(origin));
    }
    if (!(glm::dot(sum, sum) > 0.0) || !std::isfinite(glm::dot(sum, sum))) {
        return false;
    }
    const auto abs  = glm::abs(sum);
    const int  drop = abs.x >= abs.y && abs.x >= abs.z ? 0 : abs.y >= abs.z ? 1 : 2;
    projected_.clear();
    for (auto id : loop) {
        const auto d = glm::dvec3(points[id]) - glm::dvec3(origin);
        projected_.push_back({
            id, {d[drop == 0 ? 1 : 0], d[drop == 2 ? 1 : 2]}
        });
    }
    const size_t n        = projected_.size();
    double       area     = 0;
    auto         previous = projected_.back().point_;
    for (auto& corner : projected_) {
        const auto p = corner.point_;
        area += double(previous.x) * p.y - double(p.x) * previous.y;
        previous = p;
    }
    if (area == 0.0 || !std::isfinite(area)) {
        return false;
    }
    clockwise_ = area < 0;
    if (clockwise_) {
        std::reverse(projected_.begin() + 1, projected_.end());
    }

    /*
     * Positive local turns alone also admit a star winding twice around its center.
     * Require each fan triangle to turn consistently within the first edge's half-plane.
     */
    convex_          = true;
    const auto first = projected_[0].point_, second = projected_[1].point_;
    for (size_t i = 0; i < n; ++i) {
        const auto a = projected_[i].point_, b = projected_[(i + 1) % n].point_;
        const auto c = projected_[(i + 2) % n].point_;
        if (Turn(a, b, c) <= 0.0 || (i >= 2 && (Turn(first, second, a) <= 0.0 ||
                                                Turn(first, projected_[i - 1].point_, a) <= 0.0))) {
            convex_ = false;
            break;
        }
    }
    auto direction =
        n == 3 ? glm::cross(points[loop[1]] - origin, points[loop[2]] - origin) : glm::vec3(sum);
    const auto squared = glm::dot(direction, direction);
    if (!(squared > 1e-30f) || !std::isfinite(squared)) {
        direction = glm::vec3(glm::normalize(sum));
    }
    direction_ = direction;
    return convex_ || !checkBoundary || IsSimple();
}

/**
 * @brief Removes clipping slivers caused by rounding a point on a straight side.
 * @param points Source positions used by the projection.
 * @param triangles Checked counterclockwise triples before restoring source winding.
 */
void FaceTriangles::Stabilize(
    std::span<const glm::vec3>         points,
    std::span<std::array<unsigned, 3>> triangles) const {
    /*
     * Match the dominant projection used by Prepare and the clipping routine.
     * The original slots and every boundary edge must survive a diagonal swap.
     */
    const auto normal = glm::abs(direction_);
    const int  drop   = normal.x >= normal.y && normal.x >= normal.z ? 0
                        : normal.y >= normal.z                       ? 1
                                                                     : 2;
    const auto point  = [&](unsigned id) { return glm::dvec3(points[id]); };
    const auto key    = [](unsigned a, unsigned b) { return (uint64_t(a) << 32) | b; };
    std::unordered_map<uint64_t, size_t> neighbors;
    const auto                           index = [&](size_t slot) {
        const auto& tri = triangles[slot];
        for (size_t i = 0; i < 3; ++i) {
            neighbors[key(tri[i], tri[(i + 1) % 3])] = slot;
        }
    };

    for (size_t slot = 0; slot < triangles.size(); ++slot) {
        auto&            ear = triangles[slot];
        const auto       x = point(ear[0]), y = point(ear[1]), z = point(ear[2]);
        const auto       area      = glm::cross(y - x, z - x);
        const auto       squared   = [](glm::dvec3 v) { return glm::dot(v, v); };
        const auto       scale     = std::max({squared(x), squared(y), squared(z)});
        constexpr auto   kRounding = 2. * std::numeric_limits<float>::epsilon();
        const auto       threshold = scale * kRounding * kRounding;
        const std::array lengths{squared(y - x), squared(z - y), squared(x - z)};
        const auto       longest = std::ranges::max_element(lengths);
        if (squared(area) > threshold * (*longest)) {
            continue;
        }

        /*
         * The opposite directed side must be an internal diagonal. Construct
         * adjacency only when a thin ear is present, then update just two entries.
         */
        if (neighbors.empty()) {
            neighbors.reserve(3 * triangles.size());
            for (size_t i = 0; i < triangles.size(); ++i) {
                index(i);
            }
        }
        const auto edge = size_t(longest - lengths.begin());
        const auto from = ear[edge], to = ear[(edge + 1) % 3], tip = ear[(edge + 2) % 3];
        const auto found = neighbors.find(key(to, from));
        if (found == neighbors.end()) {
            continue;
        }
        const auto other    = found->second;
        auto&      adjacent = triangles[other];
        const auto opposite =
            adjacent[(std::ranges::find(adjacent, to) - adjacent.begin() + 2) % 3];

        /*
         * Restrict the change to a rounded sample on the diagonal. Both new
         * triangles must have a reliable altitude and positive projected area.
         */
        const auto a = point(from), b = point(to), c = point(tip), d = point(opposite);
        const auto first = glm::cross(d - a, c - a), second = glm::cross(b - d, c - d);
        const auto limit =
            threshold * std::max({*longest, squared(d - a), squared(d - b), squared(d - c)});
        if (glm::dot(c - a, b - c) <= 0 || squared(first) <= limit || squared(second) <= limit ||
            (drop == 1 ? first[drop] >= 0 || second[drop] >= 0
                       : first[drop] <= 0 || second[drop] <= 0)) {
            continue;
        }
        neighbors.erase(found);
        neighbors.erase(key(from, to));
        ear      = {from, opposite, tip};
        adjacent = {opposite, to, tip};
        index(slot);
        index(other);
    }
}

/**
 * @brief Adds the supplied elements after the existing data.
 * @param points Points in model coordinates.
 * @param loop Boundary indices in cyclic order.
 * @param triangles Triangles in input order.
 * @param normals Normals.
 * @param checkBoundary Test the boundary before clipping when requested.
 */
void FaceTriangles::Append(
    std::span<const glm::vec3> points,
    std::span<const uint32_t>  loop,
    std::vector<uint32_t>&     triangles,
    std::vector<glm::vec3>&    normals,
    bool                       checkBoundary) {
    if (!Prepare(points, loop, checkBoundary)) {
        return;
    }
    const size_t n     = loop.size();
    const auto   start = triangles.size();
    if (convex_) {
        for (size_t i = 2; i < n; ++i) {
            Emit(triangles, 0, i - 1, i);
        }
    } else if (!checkBoundary && n > 80) {
        /*
         * The linked ring narrows point searches by coordinate and avoids
         * moving a long suffix after every ear. An incomplete ring is left
         * for direct emission, with no partial triangle data appended.
         */
        const auto slots = clipper_.Clip(projected_, true);
        if (slots.size() != 3 * (n - 2)) {
            return;
        }
        for (size_t i = 0; i < slots.size(); i += 3) {
            Emit(triangles, slots[i], slots[i + 1], slots[i + 2]);
        }
    } else if (!Clip(triangles)) {
        triangles.resize(start);
        return;
    }
    normals.insert(normals.end(), (triangles.size() - start) / 3, direction_);
}
}
