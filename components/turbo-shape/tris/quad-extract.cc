/**
 * @file quad-extract.cc
 * @brief Resolves compatible triangle pairs and singular cells of the square lattice.
 */

#include "quad-field.h"
#include "base/graph/maximum-flow.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {
namespace {

/**
 * @brief Traverses both incident triangles without their shared diagonal.
 * @param field Oriented triangle adjacency.
 * @param edge Interior halfedge of the first triangle.
 * @return Four polygon corners in the original winding order.
 */
Quad Ring(const Field& field, Index edge) {
    const auto  twin = field.twin_[edge];
    const auto& v    = field.corners_;
    return {v[edge], v[Next(Next(twin))], v[twin], v[Next(Next(edge))]};
}

/**
 * @brief Measures distortion of a candidate cell in both tangent frames.
 * @param field Solved tangent and position fields.
 * @param edge Shared side of two prospective half cells.
 * @return Nonnegative integer cost, or a negative value for a fold or concave corner.
 */
int Cost(const Field& field, Index edge) {
    const auto  f = edge / 3, g = field.twin_[edge] / 3;
    const auto& p      = field.points_;
    const Vec   normal = field.normals_[f] + field.normals_[g];
    if (glm::dot(normal, normal) < 2) {
        return -1;
    }
    const auto q       = Ring(field, edge);
    double     penalty = 0;
    for (int i = 0; i < 4; ++i) {
        const Vec a = p[q[i]], b = p[q[(i + 1) % 4]], c = p[q[(i + 2) % 4]];
        const Vec side = glm::normalize(b - a);
        const Vec next = glm::normalize(c - b);
        if (glm::dot(glm::cross(side, next), normal) < 0.1) {
            return -1;
        }
        const auto   face = i < 2 ? g : f;
        const Vec    u = field.directions_[face], v = glm::cross(field.normals_[face], u);
        const double alignment = std::max(std::abs(glm::dot(u, side)), std::abs(glm::dot(v, side)));
        const Vec    delta     = (a - field.origins_[face]) / field.spacing_[face];
        const double x         = std::remainder(glm::dot(delta, u), 1.);
        const double y         = std::remainder(glm::dot(delta, v), 1.);
        penalty += std::abs(glm::dot(side, next)) + 1. - alignment + 0.1 * (x * x + y * y);
    }

    return static_cast<int>(std::round(100 * std::max(0., penalty)));
}

/**
 * @brief Alternates the two triangle roles across the dual graph of admissible cells.
 * @param field Triangle complex.
 * @param costs Per-side penalties with negative values denoting locked edges.
 * @return Binary role per triangle. Odd cycles leave a cut at a frame singularity.
 */
std::vector<int> Color(const Field& field, std::span<const int> costs) {
    std::vector<int>   role(field.normals_.size(), -1);
    std::vector<Index> active;
    for (Index f = 0; f < role.size(); ++f) {
        if (role[f] >= 0) {
            continue;
        }
        role[f] = 0;
        active.assign(1, f);
        for (size_t i = 0; i < active.size(); ++i) {
            const auto face = active[i];
            for (Index e = face * 3; e < face * 3 + 3; ++e) {
                const auto next = field.twin_[e] / 3;
                if (costs[e] >= 0 && role[next] < 0) {
                    role[next] = 1 - role[face];
                    active.push_back(next);
                }
            }
        }
    }

    return role;
}

/**
 * @brief Sends a unit between two triangles when they can share a lattice diagonal.
 * @param field Solved frames and triangle connectivity.
 * @param minimumCost Whether to prefer the lowest total distortion at equal cardinality.
 * @return Matched halfedge for each face or the end offset at a singular cell.
 */
std::vector<Index> Match(const Field& field, bool minimumCost) {
    const auto       count = field.normals_.size();
    std::vector<int> costs(field.corners_.size(), -1);
    for (Index i = 0; i < costs.size(); ++i) {
        const auto j = field.twin_[i];
        if (i < j && !field.fixed_[i]) {
            costs[i] = costs[j] = Cost(field, i);
        }
    }
    const auto        role = Color(field, costs);
    Base::MaximumFlow flow;
    flow.Reset(static_cast<int>(count) + 2);
    std::vector<int>   weights(count);
    std::vector<Index> arcs;
    for (Index f = 0; f < count; ++f) {
        if (role[f]) {
            flow.AddArc(f + 1, count + 1, 1, 0);
        } else {
            flow.AddArc(0, f + 1, 1, 0);
            for (Index e = 3 * f; e < 3 * f + 3; ++e) {
                if (costs[e] >= 0 && role[field.twin_[e] / 3]) {
                    arcs.push_back(e);
                }
            }
        }
    }
    std::stable_sort(
        arcs.begin(), arcs.end(), [&](Index a, Index b) { return costs[a] < costs[b]; });
    for (auto e : arcs) {
        flow.AddArc(e / 3 + 1, field.twin_[e] / 3 + 1, 1, 0);
        if (minimumCost) {
            weights.push_back(costs[e]);
        }
    }
    if (minimumCost) {
        (void)flow.ComputeMinimumCost(weights);
    } else {
        (void)flow.Compute();
    }
    std::vector<Index> matches(count, field.corners_.size());
    for (size_t i = 0; i < arcs.size(); ++i) {
        if (flow.Flow(count + i)) {
            const auto edge = arcs[i], twin = field.twin_[edge];
            matches[edge / 3] = edge;
            matches[twin / 3] = twin;
        }
    }

    return matches;
}
}

/**
 * @brief Extracts cells with the same split on both sides of each shared edge.
 * @param minimumCost Whether to optimize integer flow costs.
 * @return Conforming patches that reference the expanded vertex array.
 */
std::vector<Quad> Field::Extract(bool minimumCost) {
    const auto matches = Match(*this, minimumCost);
    const bool split = std::find(matches.begin(), matches.end(), corners_.size()) != matches.end();
    std::unordered_map<uint64_t, Index> midpoint;
    auto                                middle = [&](Index a, Index b) {
        const auto [it, created] = midpoint.try_emplace(Key(a, b), points_.size());
        if (created) {
            points_.push_back((points_[a] + points_[b]) * 0.5);
        }

        return it->second;
    };
    std::vector<Quad> result;
    for (Index f = 0; f < matches.size(); ++f) {
        const auto edge   = matches[f];
        const bool paired = edge != corners_.size();
        if (paired && twin_[edge] < edge) {
            continue;
        }
        const Quad q = paired ? Ring(*this, edge)
                              : Quad{corners_[3 * f], corners_[3 * f + 1], corners_[3 * f + 2], 0};
        if (!split) {
            result.push_back(q);
            continue;
        }

        /*
         * A triangle around a singularity has odd boundary length. Split its neighbors
         * on the same edge midpoints so no hanging nodes appear on the common contour.
         */
        const int n = paired ? 4 : 3;
        Vec       center(0);
        for (int i = 0; i < n; ++i) {
            center += points_[q[i]];
        }
        const Index id = points_.size();
        points_.push_back(center / double(n));
        for (int i = 0; i < n; ++i) {
            const auto a = q[i], b = q[(i + 1) % n], c = q[(i + n - 1) % n];
            result.push_back({a, middle(a, b), id, middle(c, a)});
        }
    }

    return result;
}
}
