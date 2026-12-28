/**
 * @file edge-chain.cc
 * @brief Follows oriented tangent strings and expands retained crease selections.
 * @details Adapted from NVIDIA SMLib SmEdge, SmVertex, SmVector3d and SolidCore tangent.
 * See solid/NOTICE.
 */

#include "body-query.h"

#include "solid/held/held-body.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point = glm::dvec3;
using Index = std::uint32_t;

/**
 * @brief Evaluates the one-sided derivative pointing away from a vertex.
 * @param query Immutable edge evaluator.
 * @param shell Oriented native boundary.
 * @param h Outgoing use at the selected vertex.
 * @return Unscaled tangent, absent for a closed edge or failed evaluation.
 */
std::optional<Point> Leaving(const BodyQuery& query, const Boundary& shell, Index h) {
    const auto& use = shell.uses_[h];
    if (use.vertex_ == shell.uses_[use.twin_].vertex_) {
        return {};
    }
    const auto range = query.EdgeInterval(use.edge_);
    if (!range) {
        return {};
    }
    const bool first = shell.edges_[use.edge_].x == h;
    const auto jet   = query.EdgeAt(use.edge_, first ? range->x : range->y);
    if (!jet) {
        return {};
    }
    return first ? jet->second : -jet->second;
}

/**
 * @brief Computes the SMLib angle, using the cross product near parallel directions.
 * @param a First unscaled derivative.
 * @param b Second unscaled derivative.
 * @return Angle in radians or no value for a singular or nonfinite tangent.
 */
std::optional<double> Angle(Point a, Point b) {
    const auto x = glm::dot(a, a), y = glm::dot(b, b);
    if (!(x > 1.e-24 && y > 1.e-24)) {
        return {};
    }
    const auto product = glm::dot(a, b);
    const auto square  = product * product / x / y;
    const auto cosine  = (product < 0. ? -1. : 1.) * std::sqrt(square);
    if (square < .81) {
        return std::acos(cosine);
    }
    const auto cross = glm::cross(a, b);
    const auto angle = std::asin(std::sqrt(glm::dot(cross, cross) / x / y));
    if (!std::isfinite(angle)) {
        return {};
    }
    return cosine < 0. ? std::numbers::pi - angle : angle;
}

/**
 * @brief Advances to the next outgoing halfedge of the same manifold vertex.
 * @param shell Verified closed shell.
 * @param h Current outgoing halfedge.
 * @return Following outgoing halfedge.
 */
Index Next(const Boundary& shell, Index h) {
    return shell.uses_[shell.uses_[h].twin_].next_;
}

/**
 * @brief Tests a normal pair at an edge station using the two actual trim parameters.
 * @param query Native surface evaluator.
 * @param shell Oriented boundary.
 * @param h Outgoing use.
 * @param fraction Position measured from the use start.
 * @param limit Tangent of the requested angle.
 * @return True for parallel or antiparallel normals within the angular tolerance.
 */
std::optional<bool>
Touch(const BodyQuery& query, const Boundary& shell, Index h, double fraction, double limit) {
    const auto normal = [&](Index i, double x) -> std::optional<Point> {
        const auto uv = shell.TrimPoint(i, x);
        if (!uv) {
            return {};
        }
        return query.FaceNormal(shell.loops_[shell.uses_[i].loop_].face_, *uv);
    };
    const auto a = normal(h, fraction), b = normal(shell.uses_[h].twin_, 1. - fraction);
    if (!a || !b) {
        return {};
    }
    return glm::length(glm::cross(*a, *b)) <= limit * std::abs(glm::dot(*a, *b));
}

/**
 * @brief Identifies the side of the material at a crease endpoint.
 * @param query Native surface evaluator.
 * @param shell Verified boundary with outward normals.
 * @param h Outgoing use.
 * @param tangent Direction away from the endpoint.
 * @param limit Tangent of the smoothness threshold.
 * @return One for a convex edge, minus one for a concave edge and zero if undecided.
 */
int Convexity(const BodyQuery& query, const Boundary& shell, Index h, Point tangent, double limit) {
    const auto t = shell.uses_[h].twin_;
    const auto x = shell.TrimPoint(h, 0.), y = shell.TrimPoint(t, 1.);
    if (!x || !y) {
        return 0;
    }
    const auto a = query.FaceNormal(shell.loops_[shell.uses_[h].loop_].face_, *x);
    const auto b = query.FaceNormal(shell.loops_[shell.uses_[t].loop_].face_, *y);
    if (!a || !b) {
        return 0;
    }
    const auto cross = glm::cross(*a, *b);
    const auto dot   = glm::dot(*a, *b);
    if (dot > 0. &&
        glm::length(cross) <= limit * (1. + 8. * std::numeric_limits<double>::epsilon()) * dot) {
        return 0;
    }
    const double side = glm::dot(cross, tangent);
    return (side > 0.) - (side < 0.);
}

/**
 * @brief Tests a two-edge curved crease for a shared tangent endpoint.
 * @param query Evaluator for the original snapshot.
 * @param shell Original incidence.
 * @param fan Outgoing uses at one vertex.
 * @param limit Tangent of the smoothness threshold.
 * @return True when two shared curved faces touch here and part along the crease.
 */
bool Closing(
    const BodyQuery&       query,
    const Boundary&        shell,
    std::span<const Index> fan,
    double                 limit) {
    if (!shell.geometry_) {
        return false;
    }
    std::array<Index, 2> crease{};
    std::size_t          count = 0;
    glm::uvec2           pair{};
    for (auto h : fan) {
        const auto twin = shell.uses_[h].twin_;
        const auto a    = shell.loops_[shell.uses_[h].loop_].face_;
        const auto b    = shell.loops_[shell.uses_[twin].loop_].face_;
        if (a == b) {
            continue;
        }
        const glm::uvec2 current(std::min(a, b), std::max(a, b));
        if (count == 2 || (count && pair != current)) {
            return false;
        }
        pair            = current;
        crease[count++] = h;
    }
    if (count != 2 || std::get_if<PlaneForm>(shell.geometry_->surfaces_[pair.x].Form()) ||
        std::get_if<PlaneForm>(shell.geometry_->surfaces_[pair.y].Form())) {
        return false;
    }
    return Touch(query, shell, crease[0], 0., limit) == true &&
           (Touch(query, shell, crease[0], .5, limit) == false ||
            Touch(query, shell, crease[1], .5, limit) == false);
}
}

/**
 * @brief Follows both parameter ends in SMLib string order without repeated front insertions.
 * @param edge Native seed id.
 * @param degrees Angular tolerance in degrees.
 * @return Contiguous directed string or no value on failure.
 */
std::optional<std::vector<OrientedEdge>> BodyQuery::TangentEdgeString(
    std::size_t edge,
    double      degrees) const {
    const auto  body  = Snapshot();
    const auto& shell = body.Shell();
    if (edge >= shell.edges_.size() || !(degrees > 0. && degrees < 90.)) {
        return {};
    }
    const double               radians = degrees * std::numbers::pi / 180.;
    std::vector<OrientedEdge>  path;
    std::vector<unsigned char> used(shell.edges_.size());
    used[edge] = 1;
    for (bool forward : {false, true}) {
        Index h = shell.edges_[edge][forward];
        for (;;) {
            const auto& current = shell.uses_[h];
            if (current.vertex_ == shell.uses_[current.twin_].vertex_) {
                break;
            }
            const auto tangent = Leaving(*this, shell, h);
            if (!tangent) {
                return {};
            }
            std::optional<Index> next;
            for (auto i = Next(shell, h); i != h; i = Next(shell, i)) {
                const auto& candidate = shell.uses_[i];
                if (used[candidate.edge_]) {
                    continue;
                }
                if (candidate.vertex_ == shell.uses_[candidate.twin_].vertex_) {
                    break;
                }
                const auto direction = Leaving(*this, shell, i);
                if (!direction) {
                    return {};
                }
                const auto angle = Angle(*tangent, -*direction);
                if (!angle) {
                    return {};
                }
                if (*angle * 180. / std::numbers::pi < degrees) {
                    next = i;
                    continue;
                }
                const auto smooth = TangentEdge(candidate.edge_, radians);
                if (!smooth) {
                    return {};
                }
                if (!*smooth) {
                    next.reset();
                    break;
                }
            }
            if (!next) {
                break;
            }
            const auto id   = shell.uses_[*next].edge_;
            const bool same = shell.edges_[id].x == *next;
            path.emplace_back(id, same == forward);
            used[id] = 1;
            h        = shell.uses_[*next].twin_;
        }
        if (!forward) {
            std::ranges::reverse(path);
            path.emplace_back(edge, true);
        }
    }
    return path;
}

/**
 * @brief Expands seeds breadth first while keeping picks and exclusions in record order.
 * @param seeds Original selected native ids.
 * @param passedOver Edges excluded from expansion.
 * @param angles Tangency and smoothness limits in radians.
 * @return Unique chain members or no value for invalid input.
 */
std::optional<std::vector<std::size_t>> HeldBody::EdgeChain(
    std::span<const std::size_t> seeds,
    std::span<const std::size_t> passedOver,
    ChainAngles                  angles) const {
    constexpr double right = std::numbers::pi / 2.;
    if (seeds.empty() || !(angles.join_ > 0. && angles.join_ < right && angles.smooth_ > 0. &&
                           angles.smooth_ < right)) {
        return {};
    }
    const auto&                shell = body_.Shell();
    std::vector<unsigned char> settled(shell.edges_.size());
    std::vector<std::size_t>   chain;
    chain.reserve(std::min(seeds.size(), shell.edges_.size()));
    for (auto e : seeds) {
        if (e >= settled.size()) {
            return {};
        }
        if (!settled[e]) {
            settled[e] = 1;
            chain.push_back(e);
        }
    }
    for (auto e : passedOver) {
        if (e >= settled.size()) {
            return {};
        }
        settled[e] = 1;
    }
    const BodyQuery    query(body_);
    const auto         limit = std::tan(angles.smooth_);
    std::vector<Index> fan;
    fan.reserve(8);
    for (std::size_t cursor = 0; cursor < chain.size(); ++cursor) {
        const auto ends = shell.edges_[chain[cursor]];
        for (auto h : {ends.x, ends.y}) {
            const auto a = Leaving(query, shell, h);
            if (!a) {
                continue;
            }
            fan.clear();
            auto i = h;
            do {
                fan.push_back(i);
                i = Next(shell, i);
            } while (i != h);
            std::ranges::sort(fan, {}, [&](Index u) { return shell.uses_[u].edge_; });
            if (angles.stop_where_creases_close_ && Closing(query, shell, fan, limit)) {
                continue;
            }
            std::optional<int> side;
            for (auto j : fan) {
                const auto id = shell.uses_[j].edge_;
                if (settled[id]) {
                    continue;
                }
                const auto faces = body_.EdgeFaces(id).value();
                if (faces.x == faces.y) {
                    continue;
                }
                const auto b = Leaving(query, shell, j);
                if (!b) {
                    continue;
                }
                const auto angle = Angle(*a, -*b);
                if (!angle || !(*angle < angles.join_)) {
                    continue;
                }
                if (!side) {
                    side = Convexity(query, shell, h, *a, limit);
                }
                if (*side && *side * Convexity(query, shell, j, *b, limit) < 0) {
                    continue;
                }

                /*
                 * Only decide smoothness after the endpoint tests. The decision
                 * applies to the entire edge, so no later fan needs to repeat it.
                 */
                settled[id] = 1;
                if (query.TangentEdge(id, angles.smooth_) == false) {
                    chain.push_back(id);
                }
            }
        }
    }
    return chain;
}

}
