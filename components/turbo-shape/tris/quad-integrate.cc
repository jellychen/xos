/**
 * @file quad-integrate.cc
 * @brief Integrates a rotationally seamless grid with even integer seam translations.
 */

#include "quad-atlas.h"
#include "quad-equations.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {
namespace {
using Term = GridEquations::Term;
using Row  = std::vector<Term>;

/**
 * @brief Cuts the dual graph into a disk and prunes removable leaves in the primal graph.
 * @param island Connected oriented triangle island.
 * @return Per-halfedge markers for nontrivial chart transitions.
 */
std::vector<unsigned char> Cut(const Atlas& island) {
    const auto&                m = island.mesh_;
    std::vector<unsigned char> cut(m.corners_.size(), 1), seen(m.normals_.size());
    std::vector<Index>         pending{0};
    seen[0] = 1;
    for (size_t i = 0; i < pending.size(); ++i) {
        const auto f = pending[i];
        for (Index e = 3 * f; e < 3 * f + 3; ++e) {
            const auto t = m.twin_[e], g = t / 3;
            if (!seen[g] && !island.rotation_[e]) {
                cut[e] = cut[t] = 0;
                seen[g]         = 1;
                pending.push_back(g);
            }
        }
    }
    std::vector<Index> degree(m.points_.size());
    for (Index e = 0; e < cut.size(); ++e) {
        degree[m.corners_[e]] += cut[e];
    }
    pending.clear();
    for (Index v = 0; v < degree.size(); ++v) {
        if (degree[v] == 1) {
            pending.push_back(v);
        }
    }
    for (size_t i = 0; i < pending.size(); ++i) {
        for (auto e : island.fans_[pending[i]]) {
            if (!cut[e] || island.rotation_[e]) {
                continue;
            }
            cut[e] = cut[m.twin_[e]] = 0;
            const auto u             = m.corners_[Next(e)];
            if (--degree[u] == 1) {
                pending.push_back(u);
            }
        }
    }
    return cut;
}

/**
 * @brief Sorts sparse coefficients and cancels repeated columns.
 * @param row Terms of a homogeneous constraint or an observation.
 */
void Collect(Row& row) {
    std::sort(row.begin(), row.end());
    size_t count = 0;
    for (const auto [i, a] : row) {
        if (count && row[count - 1].first == i) {
            row[count - 1].second += a;
        } else {
            row[count++] = {i, a};
        }
    }
    row.resize(count);
    std::erase_if(row, [](const auto& term) { return std::abs(term.second) < 1.e-12; });
}

/**
 * @brief Resolves homogeneous grid constraints using signed unions and sparse back substitution.
 * @details The first two scalars per corner are real coordinates. The second block contains
 *          translations. Keep the highest-period representatives when eliminating columns.
 */
struct Lattice {
    /**
     * @brief Signed parent links, and period zero, one or two for each coordinate.
     */
    std::vector<Term> parent_;
    std::vector<int>  period_;

    /**
     * @brief Substitutions in dependency order and per-variable sparse expansions.
     */
    std::vector<Index> order_;
    std::vector<Row>   basis_;

    /**
     * @brief Reusable row for signed equality reduction and edge observations.
     */
    Row row_;

    /**
     * @brief Creates an independent unknown for each real or integer coordinate.
     * @param size Number of scalar corner coordinates, excluding translations.
     */
    explicit Lattice(Index size) : parent_(2 * size), period_(2 * size) {
        for (Index i = 0; i < 2 * size; ++i) {
            parent_[i] = {i, 1.};
            period_[i] = i >= size ? 2 : 0;
        }
    }

    /**
     * @brief Finds the current signed representative of a scalar.
     * @param x Index and multiplier.
     * @return Root and accumulated sign.
     */
    [[nodiscard]] Term Root(Term x) const {
        while (parent_[x.first].first != x.first) {
            const auto [next, sign] = parent_[x.first];
            x.first                 = next;
            x.second *= sign;
        }
        return x;
    }

    /**
     * @brief Joins pairs related by a signed equality before full elimination.
     * @param input Homogeneous relation in original variable numbers.
     */
    void Join(std::span<const Term> input) {
        auto& row = row_;
        row.clear();
        for (auto [i, a] : input) {
            const auto [j, s] = parent_[i];
            if (j != UINT32_MAX) {
                row.emplace_back(j, a * s);
            }
        }
        /*
         * Most fan relations are already signed pairs. Preserve the
         * column ordering since it breaks ties between equal periods.
         */
        if (row.size() == 2) {
            if (row[0].first == row[1].first) {
                return;
            }
            if (row[0].first > row[1].first) {
                std::swap(row[0], row[1]);
            }
        } else if (row.size() > 2) {
            Collect(row);
        }
        if (row.size() != 2 || std::abs(row[0].second) != 1. || std::abs(row[1].second) != 1.) {
            return;
        }
        auto [x, s] = Root(row[0]);
        auto [y, t] = Root(row[1]);
        if (x == y) {
            return;
        }
        if (period_[x] < period_[y]) {
            std::swap(x, y);
        }
        parent_[y] = {x, -s * t};
    }

    /**
     * @brief Compacts representatives without changing their relative order.
     */
    void Compress() {
        for (auto& p : parent_) {
            if (p.first != UINT32_MAX) {
                p = Root(p);
            }
        }
        std::vector<Index> number(parent_.size(), UINT32_MAX);
        Index              count = 0;
        for (Index i = 0; i < parent_.size(); ++i) {
            if (parent_[i].first == i) {
                number[i]        = count;
                period_[count++] = period_[i];
            }
        }
        for (auto& p : parent_) {
            if (p.first != UINT32_MAX) {
                p.first = number[p.first];
            }
        }
        period_.resize(count);
        basis_.resize(count);
    }

    /**
     * @brief Expands a relation through the existing substitutions.
     * @param input Original coefficients.
     * @return Borrowed expansion, invalidated by the next relation or edge.
     */
    [[nodiscard]] Row& Expand(std::span<const Term> input) {
        auto& row = row_;
        row.clear();
        for (const auto& [i, a] : input) {
            const auto [j, s] = parent_[i];
            if (j != UINT32_MAX) {
                row.emplace_back(j, a * s);
            }
        }
        /*
         * A signed difference usually leaves two distinct coefficients.
         * Coincident columns still need cancellation in the original order.
         */
        if (row.size() == 2 && row[0].first != row[1].first) {
            if (row[0].first > row[1].first) {
                std::swap(row[0], row[1]);
            }
        } else {
            Collect(row);
        }
        for (;;) {
            const auto it = std::find_if(
                row.begin(), row.end(), [&](const auto& t) { return !basis_[t.first].empty(); });
            if (it == row.end()) {
                break;
            }
            const auto [col, factor] = *it;
            row.erase(it);
            for (auto [k, value] : basis_[col]) {
                if (value != 0) {
                    row.emplace_back(k, value * factor);
                }
            }
            Collect(row);
        }
        return row;
    }

    /**
     * @brief Eliminates a dependent real coordinate before an integer whenever possible.
     * @param input Exact edge, fan or sharp-line constraint.
     */
    void Eliminate(std::span<const Term> input) {
        auto& row = Expand(input);
        if (row.empty()) {
            return;
        }
        const auto cost  = [&](Term t) { return period_[t.first] * std::abs(t.second); };
        const auto pivot = std::min_element(
            row.begin(), row.end(), [&](Term a, Term b) { return cost(a) < cost(b); });
        const auto [i, scale] = *pivot;
        row.erase(pivot);
        for (auto& item : row) {
            item.second /= -scale;
        }
        if (row.empty()) {
            row.emplace_back(0, 0.);
        }
        basis_[i] = std::move(row);
        order_.push_back(i);
    }

    /**
     * @brief Reconstructs eliminated columns in reverse pivot order.
     * @param solution Free coordinates followed by scratch entries in eliminated columns.
     */
    void Restore(std::vector<double>& solution) const {
        for (auto it = order_.rbegin(); it != order_.rend(); ++it) {
            double sum = 0;
            for (auto [i, a] : basis_[*it]) {
                sum += a * solution[i];
            }
            solution[*it] = sum;
        }
    }
};

/**
 * @brief Assembles chart, seam, wheel and feature relations in a stable traversal order.
 * @param a Prepared atlas.
 * @param seam True on both sides of every cut.
 * @param apply Visitor for the sparse rows.
 */
template <class Apply>
void Relations(const Atlas& a, std::span<const unsigned char> seam, Apply&& apply) {
    const auto& m = a.mesh_;
    const auto  n = Index(m.corners_.size()), offset = 2 * n;
    const auto  rotated = [](Index base, Index component, int quarter) {
        const auto j = (component + quarter) % 4;
        return Term{base + j % 2, j < 2 ? 1. : -1.};
    };
    for (Index e = 0; e < n; ++e) {
        if (!seam[e]) {
            continue;
        }
        for (Index j = 0; j < 2; ++j) {
            const auto b = rotated(offset + 2 * m.twin_[e], j, a.rotation_[e]);
            apply(std::array<Term, 2>{
                Term{offset + 2 * e + j, 1.},
                b
            });
        }
    }
    for (Index e = 0; e < n; ++e) {
        for (Index j = 0; j < 2; ++j) {
            const auto [i, sign] = rotated(2 * Next(m.twin_[e]), j, a.rotation_[e]);
            apply(std::array<Term, 3>{
                Term{         2 * e + j,    1.},
                Term{                 i, -sign},
                Term{offset + 2 * e + j,   -1.}
            });
        }
    }

    /*
     * The net translation vanishes around a regular vertex. A cone
     * instead has a nonidentity rotation and no such translation constraint.
     */
    std::array<Row, 2> wheel;
    for (const auto& fan : a.fans_) {
        const auto start = fan.front();
        auto       e     = start;
        int        r     = 0;
        for (auto& row : wheel) {
            row.clear();
        }
        do {
            if (seam[e]) {
                for (Index j = 0; j < 2; ++j) {
                    wheel[j].push_back(rotated(offset + 2 * e, j, r));
                }
            }
            r = (r + a.rotation_[e]) % 4;
            e = Next(m.twin_[e]);
        } while (e != start);
        if (!r && !wheel[0].empty()) {
            for (const auto& row : wheel) {
                apply(row);
            }
        }
    }
    for (Index e = 0; e < n; ++e) {
        if (a.lock_[e] >= 0) {
            const auto j = Index(a.lock_[e]);
            apply(std::array<Term, 2>{
                Term{      2 * e + j,  1.},
                Term{2 * Next(e) + j, -1.}
            });
        }
    }
}
}

/**
 * @brief Solves the continuous cover, rounds the independent periods and refits free coordinates.
 * @return Whether the constrained solution gives a finite UV at each corner.
 */
bool Atlas::Integrate() {
    const auto n = Index(mesh_.corners_.size());
    if (!n || n >= UINT32_MAX / 4 || rotation_.size() != n || lock_.size() != n) {
        return false;
    }
    const auto seam = Cut(*this);
    Lattice    grid(2 * n);
    for (Index j = 0; j < 2; ++j) {
        grid.parent_[j] = {UINT32_MAX, 0.};
    }
    for (Index e = 0; e < n; ++e) {
        if (!seam[e]) {
            for (Index j = 0; j < 2; ++j) {
                grid.parent_[2 * n + 2 * e + j] = {UINT32_MAX, 0.};
            }
        }
        if (lock_[e] >= 0) {
            grid.period_[2 * e + lock_[e]] = grid.period_[2 * Next(e) + lock_[e]] = 1;
        }
    }
    Relations(*this, seam, [&](const auto& row) { grid.Join(row); });
    grid.Compress();
    Relations(*this, seam, [&](const auto& row) { grid.Eliminate(row); });

    /*
     * Model-space weights keep the derivative fit comparable when the
     * desired scales change along either of the two tangent axes.
     */
    GridEquations energy(2 * size_t(n), 4 * size_t(n));
    for (Index e = 0; e < n; ++e) {
        const auto f = e / 3;
        const auto u = mesh_.directions_[f], v = glm::cross(mesh_.normals_[f], u);
        const auto pitch = pitch_[f];
        for (Index j = 0; j < 2; ++j) {
            const std::array<Term, 2> edge{
                Term{2 * Next(e) + j,  1.},
                Term{      2 * e + j, -1.}
            };
            const auto& row = grid.Expand(edge);
            energy.AddRow(row, glm::dot(j ? v : u, Edge(e)) / pitch[j], pitch.x * pitch.y);
        }
    }
    std::vector<double> solution,
        pins(grid.period_.size(), std::numeric_limits<double>::quiet_NaN());
    if (!energy.Solve(pins, solution)) {
        return false;
    }
    for (Index i = 0; i < pins.size(); ++i) {
        if (const int period = grid.period_[i]) {
            pins[i] = period * std::round(solution[i] / period);
        }
    }
    if (!energy.Solve(pins, solution)) {
        return false;
    }
    grid.Restore(solution);
    uv_.resize(n);
    for (Index i = 0; i < 2 * n; ++i) {
        const auto [column, sign] = grid.parent_[i];
        const double value        = column == UINT32_MAX ? 0. : sign * solution[column];
        if (!std::isfinite(value)) {
            return false;
        }
        const auto nearest = std::round(value);
        uv_[i / 2][i % 2]  = std::abs(value - nearest) < .01 ? nearest : value;
    }
    return true;
}
}
