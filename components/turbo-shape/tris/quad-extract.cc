/**
 * @file quad-extract.cc
 * @brief Resolves compatible triangle pairs and singular cells of the square lattice.
 */

#include "quad-field.h"
#include "base/graph/maximum-flow.h"

#include <algorithm>
#include <queue>
#include <tuple>
#include <functional>
#include <cmath>
#include <unordered_map>
#include <utility>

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

/**
 * @brief Selects planar pairs for a reduced domain whose patch sides will all be bisected.
 * @param field Oriented triangular mesh with optimized frames.
 * @param limit Maximum number of quads for the whole domain.
 * @return Diagonal indices or an empty vector when too few pairs can be safely merged.
 */
std::vector<Index> BudgetPairs(const Field& field, size_t limit) {
    const auto& twin   = field.twin_;
    const auto& ids    = field.corners_;
    const auto& points = field.points_;
    /*
     * Two triangles normally contribute six quads. Removing their
     * common diagonal saves exactly two. A closed shell therefore
     * rounds an odd budget down to the nearest attainable even count.
     */
    if (ids.size() <= limit || field.normals_.size() > limit / 2) {
        return {};
    }
    const size_t                          required = (ids.size() - limit + 1) / 2;
    std::vector<std::pair<double, Index>> candidates;
    candidates.reserve(twin.size() / 2);
    for (Index i = 0; i < twin.size(); ++i) {
        const auto j = twin[i];
        if (j <= i || field.fixed_[i]) {
            continue;
        }
        const auto cost = Cost(field, i);
        if (cost < 0) {
            continue;
        }
        const auto q         = Ring(field, i);
        const auto alignment = glm::dot(field.normals_[i / 3], field.normals_[j / 3]);
        if (alignment < .35) {
            continue;
        }
        double skew = 0;
        for (size_t k = 0; k < 4; ++k) {
            const auto a = points[q[k]], b = points[q[(k + 1) % 4]], d = points[q[(k + 3) % 4]];
            skew = std::max(skew, std::abs(glm::dot(glm::normalize(b - a), glm::normalize(d - a))));
        }
        /*
         * Give the normal jump priority over the frame alignment cost.
         * Reject near-flat corners even if the two triangles are coplanar.
         */
        if (skew <= .963) {
            candidates.emplace_back(cost + (1. - alignment) * 1650 + skew * 250, i);
        }
    }

    std::vector<Index> degrees(points.size()), matched(field.normals_.size(), Index(twin.size()));
    for (auto v : ids) {
        ++degrees[v];
    }

    /*
     * Removing a diagonal lowers both endpoint valences. Prefer a change
     * from five to four and discourage breaking a regular four-way fan.
     * The penalty only increases as patches merge, so stale queue keys
     * are lower bounds and can be corrected lazily.
     */
    constexpr double kValenceWeight = 60.;
    const auto       penalty        = [&](Index i) {
        const auto a = degrees[ids[i]], b = degrees[ids[twin[i]]];
        const auto score = [](Index n) {
            return n == 4 ? 3. : n == 5 ? -1.5 : n >= 6 ? 4. - n : 6.;
        };
        return kValenceWeight * (score(a) + score(b));
    };
    using Candidate = std::tuple<double, Index, double>;
    std::priority_queue<Candidate, std::vector<Candidate>, std::greater<>> heap;
    for (const auto& [cost, edge] : candidates) {
        heap.emplace(cost + penalty(edge), edge, cost);
    }

    size_t count = 0;
    while (!heap.empty()) {
        const auto [key, i, base] = heap.top();
        heap.pop();
        const auto j = twin[i], a = ids[i], b = ids[j];
        /*
         * A degree-two vertex would make the two surrounding quads
         * share consecutive sides and can introduce a support edge.
         */
        if (matched[i / 3] != twin.size() || matched[j / 3] != twin.size() || degrees[a] <= 3 ||
            degrees[b] <= 3) {
            continue;
        }
        const auto value = base + penalty(i);
        if (value > key) {
            heap.emplace(value, i, base);
            continue;
        }
        --degrees[a];
        --degrees[b];
        matched[i / 3] = i;
        matched[j / 3] = j;
        if (++count == required) {
            return matched;
        }
    }

    /*
     * A greedy match can strand two triangles on opposite sides of
     * an existing pair. Alternate candidate and matched diagonals,
     * keeping the old pairs intact until a free face is reached.
     * Bound the search to four displaced pairs per path.
     */
    std::vector<unsigned char> allowed(ids.size());
    for (const auto& item : candidates) {
        const auto edge = item.second;
        allowed[edge] = allowed[twin[edge]] = 1;
    }

    const auto change = [&](Index edge, int direction) {
        degrees[ids[edge]] += direction;
        degrees[ids[twin[edge]]] += direction;
    };
    std::vector<unsigned char> seen(matched.size());
    const auto                 augment = [&](auto&& self, Index face, unsigned depth) -> bool {
        seen[face] = 1;
        for (Index side = face * 3; side < face * 3 + 3; ++side) {
            const auto other = twin[side], next = other / 3, old = matched[next];
            if (!allowed[side] || seen[next] || (!depth && old != ids.size())) {
                continue;
            }
            if (old != ids.size()) {
                if (seen[twin[old] / 3]) {
                    continue;
                }
                change(old, 1);
            }
            bool valid = degrees[ids[side]] > 3 && degrees[ids[other]] > 3;
            if (valid) {
                change(side, -1);
                seen[next] = 1;
                valid = old == ids.size() || self(self, twin[old] / 3, depth - 1);
                seen[next] = 0;
                if (valid) {
                    matched[face] = side;
                    matched[next] = other;
                    seen[face]    = 0;
                    return true;
                }
                change(side, 1);
            }
            if (old != ids.size()) {
                change(old, -1);
            }
        }
        seen[face] = 0;
        return false;
    };

    for (unsigned depth : {1u, 2u, 3u, 4u}) {
        for (Index f = 0; f < matched.size(); ++f) {
            if (matched[f] == ids.size() && augment(augment, f, depth) && ++count == required) {
                return matched;
            }
        }
    }
    return {};
}
}

/**
 * @brief Extracts cells with the same split on both sides of each shared edge.
 * @param minimumCost Whether to optimize integer flow costs.
 * @param budget Maximum cell count when every coarse patch edge can be bisected.
 * @return Conforming patches that reference the expanded vertex array.
 */
std::vector<Quad> Field::Extract(bool minimumCost, size_t budget) {
    auto       matches = budget && !minimumCost ? BudgetPairs(*this, budget) : std::vector<Index>{};
    const bool splitAll = !matches.empty();
    if (!splitAll) {
        matches = Match(*this, minimumCost);
    }
    /*
     * Propagate a split only to the opposite side of a matched patch.
     * Adjacent sheets share a midpoint, while tracks that never meet a
     * residual triangle keep their original resolution.
     */
    std::vector<unsigned char> split(corners_.size(), splitAll);
    for (Index f = 0; f < matches.size(); ++f) {
        if (matches[f] != corners_.size()) {
            continue;
        }
        for (Index start = 3 * f; start < 3 * f + 3; ++start) {
            Index e = start;
            while (!split[e]) {
                const auto t = twin_[e];
                split[e] = split[t] = 1;
                const auto pair     = matches[t / 3];
                if (t == e || pair == corners_.size()) {
                    break;
                }
                const auto opposite = Next(twin_[pair]);
                e                   = t == Next(pair) ? opposite : Next(opposite);
            }
        }
    }
    std::unordered_map<uint64_t, Index> midpoint;
    auto                                middle = [&](Index a, Index b) {
        const auto [it, created] = midpoint.try_emplace(Key(a, b), points_.size());
        if (created) {
            points_.push_back((points_[a] + points_[b]) * 0.5);
            if (constraints_.contains(Key(a, b))) {
                constraints_.insert(Key(a, it->second));
                constraints_.insert(Key(it->second, b));
            }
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
        if (paired) {
            const auto side = Next(twin_[edge]);
            const bool u = split[side], v = split[Next(side)];
            if (!u && !v) {
                result.push_back(q);
                continue;
            }
            if (u != v) {
                const unsigned i = u ? 0 : 1;
                const auto     a = q[i], b = q[i + 1], c = q[i + 2], d = q[(i + 3) % 4];
                const auto     first = middle(a, b), last = middle(c, d);
                result.push_back({a, first, last, d});
                result.push_back({first, b, c, last});
                continue;
            }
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
