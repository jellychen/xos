/**
 * @file bridge-rail.cc
 * @brief Picks, orients and samples straight chains on planar shell boundaries.
 * @details Adapted from SolidCraft bridge::chain, ChainLine, support_faces and
 * pair_with for open chains. See solid/NOTICE.
 */

#include "bridge-rail.h"

#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace XOS::TS::Solid::Detail {
using Point = glm::dvec3;

namespace {

/**
 * @brief Measures the distance to the closest of the 33 native pick samples.
 * @param a Start of the straight edge.
 * @param b End of the straight edge.
 * @param pick Query point.
 * @return Distance in world units.
 */
double PickDistance(Point a, Point b, Point pick) {
    const Point  d    = b - a;
    const double t    = std::clamp(glm::dot(pick - a, d) / glm::dot(d, d), 0., 1.);
    const double slot = std::round(32. * t);
    return glm::distance(pick, a + d * (slot / 32.));
}

/**
 * @brief Selects one connected edge chain in the original pick order.
 * @param body Source of planar topology.
 * @param picks Finite points close to the selected edges.
 * @return Ordered segments with support normals or an empty chain on failure.
 */
std::vector<BridgeRail> Chain(const Body& body, std::span<const Point> picks) {
    const auto& shell = body.Shell();
    if (shell.geometry_ || picks.empty() || picks.size() > 10000 || shell.vertices_.empty()) {
        return {};
    }
    auto lo = shell.vertices_.front(), hi = lo;
    for (auto p : shell.vertices_) {
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
    }
    const double             tolerance = glm::distance(lo, hi) * .05 + 1e-6;
    std::vector<std::size_t> pool;
    std::vector<bool>        seen(shell.edges_.size());
    for (Point pick : picks) {
        if (!Finite(pick)) {
            return {};
        }
        std::size_t found = shell.edges_.size();
        double      best  = std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < shell.edges_.size(); ++i) {
            const auto ends = *body.EdgeVertices(i);
            const auto distance =
                PickDistance(shell.vertices_[ends.x], shell.vertices_[ends.y], pick);
            if (distance < best) {
                found = i;
                best  = distance;
            }
        }
        if (!(best <= tolerance) || found == seen.size()) {
            return {};
        }
        if (!seen[found]) {
            pool.push_back(found);
            seen[found] = true;
        }
    }

    std::vector<BridgeRail> rail;
    rail.reserve(pool.size());
    auto append = [&](std::size_t i, glm::uvec2 ends) {
        const auto uses = *body.EdgeFaces(i);
        rail.push_back({
            shell.vertices_[ends.x],
            shell.vertices_[ends.y],
            {&shell.faces_[uses.x].plane_, &shell.faces_[uses.y].plane_}
        });
    };
    auto ends = *body.EdgeVertices(pool.front());
    append(pool.front(), ends);
    pool.erase(pool.begin());
    auto extend = [&](unsigned& tip, bool head) {
        while (!pool.empty()) {
            const auto next = std::find_if(pool.begin(), pool.end(), [&](std::size_t id) {
                const auto pair = *body.EdgeVertices(id);
                return pair.x == tip || pair.y == tip;
            });
            if (next == pool.end()) {
                break;
            }
            auto pair = *body.EdgeVertices(*next);
            if ((pair.x == tip) == head) {
                std::swap(pair.x, pair.y);
            }
            tip = head ? pair.x : pair.y;
            append(*next, pair);
            pool.erase(next);
        }
    };
    extend(ends.y, false);
    const auto tail = rail.size();
    extend(ends.x, true);
    if (!pool.empty() || ends.x == ends.y) {
        return {};
    }
    std::reverse(rail.begin(), rail.begin() + tail);
    std::reverse(rail.begin(), rail.end());

    double length = 0.;
    for (auto& edge : rail) {
        edge.offset_ = length;
        edge.length_ = glm::distance(edge.a_, edge.b_);
        length += edge.length_;
    }
    if (!(length > 1e-9) || !std::isfinite(length)) {
        return {};
    }
    return rail;
}

}

/**
 * @brief Selects a continuous open chain.
 * @param body Retained planar solid.
 * @param picks Edge selection points.
 * @return Ordered chain or empty on unsupported geometry.
 */
std::vector<BridgeRail> BridgeRail::Pick(const Body& body, std::span<const Point> picks) {
    return Chain(body, picks);
}

/**
 * @brief Locates the closest point on a chain of exact line segments.
 * @param rail Nonempty open chain.
 * @param point Query point on or near the chain.
 * @return Arc coordinate and point distance.
 */
glm::dvec2 BridgeRail::Nearest(std::span<const BridgeRail> rail, Point point) {
    glm::dvec2 result{0., std::numeric_limits<double>::infinity()};
    for (const auto& edge : rail) {
        const auto   d        = edge.b_ - edge.a_;
        const double t        = std::clamp(glm::dot(point - edge.a_, d) / glm::dot(d, d), 0., 1.);
        const double distance = glm::distance(point, edge.a_ + t * d);
        if (distance < result.y) {
            result = {edge.offset_ + t * edge.length_, distance};
        }
    }
    return result;
}

/**
 * @brief Evaluates the station in its own straight span.
 * @param rail Nonempty open chain.
 * @param s Distance from the start.
 * @return Point and containing segment.
 */
std::pair<Point, const BridgeRail*> BridgeRail::At(std::span<const BridgeRail> rail, double s) {
    auto pos =
        std::lower_bound(rail.begin(), rail.end() - 1, s, [](const auto& edge, double value) {
            return edge.offset_ + edge.length_ < value;
        });
    const double t = std::clamp((s - pos->offset_) / pos->length_, 0., 1.);
    return {pos->a_ + t * (pos->b_ - pos->a_), &*pos};
}

/**
 * @brief Selects the best facing support and departure direction per segment.
 * @param direction Direction toward the opposite boundary or alignment point.
 * @param aligned True for explicit oblique alignment.
 * @return False if neither incident plane supports the direction.
 */
bool BridgeRail::Orient(Point direction, bool aligned) {
    Point  normal{};
    double best = -1.;
    for (auto* plane : planes_) {
        const auto   n     = glm::normalize(glm::cross(plane->du_, plane->dv_));
        const double score = glm::length(direction - glm::dot(n, direction) * n);
        if (score > best) {
            best     = score;
            normal   = n;
            support_ = plane;
        }
    }
    if (best < .2) {
        return false;
    }
    leave_ = glm::normalize(direction - normal * glm::dot(direction, normal));
    if (!aligned) {
        const Point across = glm::normalize(glm::cross(normal, b_ - a_));
        leave_             = glm::dot(across, leave_) < 0. ? -across : across;
    }
    return Finite(leave_);
}

/**
 * @brief Projects through the support metric and scales its directional derivative.
 * @details Follows SMLib ComputeParamDirection, smgu_DirectionalDerivs and GetSampleValues.
 * @param delta Vector from the first rail to the second.
 * @param chord Station chord length.
 * @return Full chord derivative or empty for a singular projection.
 */
std::optional<Point> BridgeRail::Tangent(Point delta, double chord) const {
    if (!support_) {
        return {};
    }
    const auto   u = support_->du_, v = support_->dv_;
    const double a = glm::dot(u, u), b = glm::dot(u, v), c = glm::dot(v, v);
    const double s = glm::dot(u, delta), t = glm::dot(v, delta), det = a * c - b * b;
    glm::dvec2   uv{s * c - t * b, a * t - b * s};
    if (!(det > 0.) || det < 1.e-12 * std::max(std::abs(uv.x), std::abs(uv.y))) {
        return {};
    }
    uv /= det;
    // GetSampleValues normalizes once and smgu_DirectionalDerivs normalizes
    // its own copy. The second pass changes rounding on oblique contacts.
    for (unsigned pass = 0; pass < 2; ++pass) {
        const auto norm = glm::dot(uv, uv);
        if (!(norm >= 1.e-24)) {
            return {};
        }
        if (std::abs(norm - 1.) > 1.e-24) {
            uv /= std::sqrt(norm);
        }
    }
    const auto tangent = uv.x * u + uv.y * v;
    const auto size    = glm::length(tangent);
    if (!(size > 1.e-12)) {
        return {};
    }
    const auto result = tangent * chord / size;
    return Finite(result) ? std::optional(result) : std::nullopt;
}

}
