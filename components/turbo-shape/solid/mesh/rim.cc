/**
 * @file rim.cc
 * @brief Minimizes maximum dihedral angle before total area and handles large projected boundaries.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "rim.h"

#include <cmath>
#include <numbers>
#include <set>
#include <glm/common.hpp>

namespace XOS::TS::Solid::Detail::Fit {

namespace {
/**
 * @brief Stores one optimal subchain and the normal adjacent to its chord.
 */
struct Choice {
    /**
     * @brief Worst angle in radians, total area in square mm, best split and normal.
     */
    double      bend_ = 0., area_ = 0.;
    std::size_t split_ = 0;
    Point       normal_{};
};

/**
 * @brief Returns a clamped dihedral angle for two incident facets.
 * @param a Cap unit normal.
 * @param b Adjacent unit normal.
 * @return Zero if either facet lacks a usable normal.
 */
double Bend(Point a, Point b) {
    return a == Point{} || b == Point{} ? 0. : std::acos(std::clamp(glm::dot(a, b), -1., 1.));
}

/**
 * @brief Projects the rim into its oriented plane and peels the sharpest safe ears.
 * @param mesh Source coordinates.
 * @param loop Ordered vertices.
 * @param used Existing side counts.
 * @param budget Shared work limits.
 * @param normal Net unit rim normal.
 * @return Cap triangles, an empty cap if ambiguous or no value on interruption.
 */
std::optional<std::vector<Triangle>> Ears(
    const MeshRepair&      mesh,
    std::span<const Index> loop,
    const Occupancy&       used,
    Budget&                budget,
    Point                  normal) {
    std::vector<Triangle> result;
    if (normal == Point{}) {
        return result;
    }
    const auto n    = loop.size();
    const auto axis = std::abs(normal.x) < .6 ? Point(1., 0., 0.) : Point(0., 1., 0.);
    const auto u = Unit(glm::cross(axis, normal)), v = glm::cross(normal, u);
    const auto point = [&](std::size_t i) {
        return mesh.positions_[loop[i]] - mesh.positions_[loop[0]];
    };
    std::vector<glm::dvec2>  xy;
    std::vector<std::size_t> prev(n), next(n);
    glm::dvec2               lo{}, hi{};
    for (std::size_t i = 0; i < n; ++i) {
        const auto  p = point(i);
        const auto& q = xy.emplace_back(glm::dot(p, u), glm::dot(p, v));
        lo            = glm::min(lo, q);
        hi            = glm::max(hi, q);
        prev[i]       = (i + n - 1) % n;
        next[i]       = (i + 1) % n;
    }
    const auto size = std::max(hi.x - lo.x, hi.y - lo.y);
    const auto tiny = std::max(size * size * 1.e-12, std::numeric_limits<double>::min());
    const auto turn = [&](std::size_t a, std::size_t b, std::size_t c) {
        const auto x = xy[b] - xy[a], y = xy[c] - xy[a];
        return x.x * y.y - x.y * y.x;
    };
    std::set<std::size_t>                    reflex;
    std::set<std::pair<double, std::size_t>> ears;
    std::vector<double>                      score(n, -1.);
    for (std::size_t i = 0; i < n; ++i) {
        if (turn(prev[i], i, next[i]) <= tiny) {
            reflex.insert(i);
        }
    }
    const auto refresh = [&](std::size_t i) {
        const auto a = prev[i], b = next[i];
        if (score[i] >= 0.) {
            ears.erase({score[i], i});
            score[i] = -1.;
        }
        if (turn(a, i, b) <= tiny) {
            reflex.insert(i);
            return true;
        }
        reflex.erase(i);
        if (used.contains(Edge(loop[a], loop[b]))) {
            return true;
        }
        for (auto j : reflex) {
            if (!budget.left_ || ((--budget.left_ & 65535u) == 0 && !budget.Allow())) {
                return false;
            }
            if (j != a && j != b && j != i && turn(a, i, j) >= 0. && turn(i, b, j) >= 0. &&
                turn(b, a, j) >= 0.) {
                return true;
            }
        }
        const auto   x = point(a) - point(i), y = point(b) - point(i);
        const double den = std::sqrt(glm::dot(x, x) * glm::dot(y, y));
        score[i] =
            den > 0. ? std::acos(std::clamp(glm::dot(x, y) / den, -1., 1.)) : std::numbers::pi;
        ears.emplace(score[i], i);
        return true;
    };
    for (std::size_t i = 0; i < n; ++i) {
        if (!refresh(i)) {
            return std::nullopt;
        }
    }
    std::size_t last = 0;
    for (auto left = n; left > 3; --left) {
        if (ears.empty()) {
            return std::vector<Triangle>{};
        }
        if ((left & 1023u) == 0 && !budget.Allow()) {
            return std::nullopt;
        }
        const auto i = ears.begin()->second;
        ears.erase(ears.begin());
        const auto a = prev[i], b = next[i];
        result.emplace_back(loop[a], loop[i], loop[b]);
        last    = a;
        next[a] = b;
        prev[b] = a;
        if (!refresh(a) || !refresh(b)) {
            return std::nullopt;
        }
    }
    if (turn(prev[last], last, next[last]) <= tiny) {
        return std::vector<Triangle>{};
    }
    result.emplace_back(loop[prev[last]], loop[last], loop[next[last]]);
    return result;
}
}

/**
 * @brief Solves boundary subchains in increasing length with stable leftmost ties.
 * @param mesh Detached mesh.
 * @param loop Counter-wound hole boundary.
 * @param rim Adjacent normal per oriented boundary edge.
 * @param used Current occupied edges.
 * @param budget Remaining work and cooperative stop.
 * @return Cap or no value when interrupted.
 */
std::optional<std::vector<Triangle>> Cap(
    const MeshRepair&      mesh,
    std::span<const Index> loop,
    std::span<const Point> rim,
    const Occupancy&       used,
    Budget&                budget) {
    const auto n = loop.size();
    if (n == 3) {
        return std::vector<Triangle>{
            {loop[0], loop[1], loop[2]}
        };
    }
    Point total{};
    for (std::size_t i = 1; i + 1 < n; ++i) {
        total += Cross(mesh, {loop[0], loop[i], loop[i + 1]});
    }
    const auto normal = Unit(total);
    if (n > 300) {
        return Ears(mesh, loop, used, budget, normal);
    }
    if (!budget.Allow(n * n * n / 6)) {
        return std::nullopt;
    }

    constexpr double    crossing = 2. * std::numbers::pi;
    std::vector<Choice> table(n * n);
    std::vector<bool>   blocked(n * n);
    for (std::size_t i = 0; i + 1 < n; ++i) {
        table[i * n + i + 1].normal_ = rim[i];
        for (std::size_t k = i + 2; k < n; ++k) {
            blocked[i * n + k] = (k - i != n - 1 && used.contains(Edge(loop[i], loop[k])));
        }
    }
    for (std::size_t span = 2; span < n; ++span) {
        if (!budget.Allow()) {
            return std::nullopt;
        }
        for (std::size_t i = 0; i + span < n; ++i) {
            const auto k    = i + span;
            auto&      best = table[i * n + k];
            best.bend_      = crossing;
            for (auto j = i + 1; j < k; ++j) {
                if (blocked[i * n + j] || blocked[j * n + k] || blocked[i * n + k]) {
                    continue;
                }
                const auto& a    = table[i * n + j];
                const auto& b    = table[j * n + k];
                const auto  area = Cross(mesh, {loop[i], loop[j], loop[k]});
                const auto  own  = Unit(area);
                double      bend = own == Point{} ? std::numbers::pi
                                                  : std::max(Bend(own, a.normal_), Bend(own, b.normal_));
                if (span == n - 1) {
                    bend = std::max(bend, Bend(own, rim.back()));
                }
                bend           = std::max({bend, a.bend_, b.bend_});
                const auto sum = a.area_ + b.area_ + glm::length(area) * .5;
                if (std::abs(bend - best.bend_) > 1.e-9 ? bend < best.bend_ : sum < best.area_) {
                    best = {bend, sum, j, own};
                }
            }
        }
    }

    std::vector<Triangle> result;
    if (table[n - 1].bend_ >= crossing - 1.e-9) {
        return result;
    }
    const bool flat = std::all_of(loop.begin(), loop.end(), [&](Index i) {
        return std::abs(glm::dot(mesh.positions_[i] - mesh.positions_[loop[0]], normal)) <= 1.e-3;
    });
    std::vector<std::pair<std::size_t, std::size_t>> work{
        {0, n - 1}
    };
    while (!work.empty()) {
        const auto [i, k] = work.back();
        work.pop_back();
        if (k <= i + 1) {
            continue;
        }
        const auto j = table[i * n + k].split_;
        const auto t = Triangle(loop[i], loop[j], loop[k]);
        if (flat && glm::dot(Cross(mesh, t), normal) < 0.) {
            return Ears(mesh, loop, used, budget, normal);
        }
        result.push_back(t);
        work.emplace_back(i, j);
        work.emplace_back(j, k);
    }
    return result;
}

}
