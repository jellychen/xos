/**
 * @file quad-valence.cc
 * @brief Balances high valences, joins opposite defects and removes doublets.
 */

#include "quad-stars.h"

#include <cmath>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {
namespace {
using Set  = GridPatch::Set;
using Ring = GridPatch::Ring;

/**
 * @brief Returns the opposite path along an oriented quad.
 * @param row Input quad.
 * @param a Starting vertex.
 * @param b Ending vertex of the shared side.
 * @return Remaining vertices in winding order, or an empty list.
 */
Ring Across(const Ring& row, Index a, Index b) {
    if (row.size() != 4) {
        return {};
    }
    const auto k = GridStars::Offset(row, a);
    if (k == 4 || row[(k + 1) % 4] != b) {
        return {};
    }
    return {row[(k + 2) % 4], row[(k + 3) % 4]};
}

/**
 * @brief Applies one of the two diagonal reduction rules to disjoint neighborhoods.
 * @param patch Editable chart mesh.
 * @param paired Require two opposite valence-three points, otherwise allow one.
 */
void Reduce(GridPatch& patch, bool paired) {
    GridStars                    g(patch);
    Set                          seeds;
    std::unordered_set<uint64_t> rejected;
    g.Build();
    for (;;) {
        const auto& neighbors = g.neighbors_;
        Set         busy;
        for (Index f = 0; f < patch.faces_.size(); ++f) {
            const auto& row = patch.faces_[f];
            if (!GridStars::Simple(row, 4) || std::any_of(row.begin(), row.end(), [&](Index v) {
                    return v >= g.border_.size() || g.border_[v] || busy.contains(v);
                })) {
                continue;
            }
            for (size_t i = 0; i < (paired ? 2 : 4); ++i) {
                const auto a = row[i], b = row[(i + 2) % 4], c = row[(i + 1) % 4],
                           d   = row[(i + 3) % 4];
                const auto key = Key(a, b);
                const auto low = [&](Index v) {
                    return neighbors[v].size() == 3 && g.fans_[v].size() == 3;
                };
                if (!low(a) || (paired && !low(b)) || g.Linked(a, b) || rejected.contains(key)) {
                    continue;
                }
                if (std::min(neighbors[c].size(), neighbors[d].size()) < (paired ? 4u : 5u)) {
                    continue;
                }
                if (std::count_if(neighbors[a].begin(), neighbors[a].end(), [&](Index v) {
                        return g.Linked(b, v);
                    }) != 2) {
                    continue;
                }
                Set region;
                for (auto v : {a, b}) {
                    for (auto id : g.fans_[v]) {
                        const auto& corners = patch.faces_[id];
                        region.insert(corners.begin(), corners.end());
                    }
                }
                if (std::any_of(
                        region.begin(), region.end(), [&](Index v) { return busy.contains(v); })) {
                    continue;
                }
                if (!g.Contract({key}, {f}, {}, seeds, true)) {
                    if (paired) {
                        rejected.insert(key);
                    }
                    continue;
                }
                seeds.insert(c);
                seeds.insert(d);
                busy.insert(region.begin(), region.end());
                busy.insert(Index(patch.points_.size() - 1));
                break;
            }
            if (paired && !busy.empty()) {
                break;
            }
        }
        if (busy.empty()) {
            break;
        }
    }
    patch.Finish(seeds);
}
}

/**
 * @brief Switches the shared diagonal of two quads when the total valence penalty drops.
 */
void GridPatch::Rotate() {
    GridStars g(*this);
    Set       seeds;
    for (;;) {
        g.Build();
        Set        busy;
        const auto degree = [&](Index v) { return int(g.neighbors_[v].size()); };
        for (auto key : g.Interior()) {
            const Index a = Index(key >> 32), b = Index(key);
            if (degree(a) <= 4 || degree(b) <= 4 || g.border_[a] || g.border_[b]) {
                continue;
            }
            auto [i, j] = g.sides_.at(key);
            auto first  = Across(faces_[i], a, b);
            if (first.empty()) {
                std::swap(i, j);
                first = Across(faces_[i], a, b);
            }
            auto second = Across(faces_[j], b, a);
            if (first.empty() || second.empty()) {
                continue;
            }
            Ring rim{b, first[0], first[1], a, second[0], second[1]};
            if (!GridStars::Simple(rim, 6) ||
                std::any_of(rim.begin(), rim.end(), [&](Index v) { return busy.contains(v); })) {
                continue;
            }
            const auto normal = g.Normal(faces_[i]) + g.Normal(faces_[j]);
            int        gain   = 0;
            double     shape  = 0;
            Ring       best, other;
            for (size_t k : {1, 2}) {
                const Index x = rim[k], y = rim[k + 3];
                if (g.border_[x] || g.border_[y] || g.Linked(x, y)) {
                    continue;
                }
                const int improvement = 2 * ((degree(x) < 4) + (degree(y) < 4));
                if (!improvement || improvement < gain) {
                    continue;
                }
                const auto slice = [&](size_t start) {
                    Ring cell;
                    for (size_t t = 0; t < 4; ++t) {
                        cell.push_back(rim[(start + t) % 6]);
                    }
                    return cell;
                };
                auto u = slice(k), v = slice(k + 3);

                /*
                 * Both new cells contain the absent diagonal. A prior edit
                 * touching either endpoint would already have marked it busy.
                 */
                if (glm::dot(normal, g.Normal(u)) <= 0 || glm::dot(normal, g.Normal(v)) <= 0) {
                    continue;
                }
                double score = g.Quality(u) + g.Quality(v);
                if (improvement == gain && score <= shape) {
                    continue;
                }
                gain  = improvement;
                shape = score;
                best  = std::move(u);
                other = std::move(v);
            }
            if (!gain) {
                continue;
            }
            faces_[i] = std::move(best);
            faces_[j] = std::move(other);
            busy.insert(rim.begin(), rim.end());
        }
        if (busy.empty()) {
            break;
        }
        seeds.insert(busy.begin(), busy.end());
    }
    Smooth(&seeds);
}

/**
 * @brief Closes a quad with a valence-three vertex on each end of a diagonal.
 */
void GridPatch::Diagonals() {
    Reduce(*this, true);
}

/**
 * @brief Joins a valence-three corner to its opposite when both sides can lose an edge.
 */
void GridPatch::Corners() {
    Reduce(*this, false);
}

/**
 * @brief Replaces two quads sharing consecutive edges with their outer four-cycle.
 */
void GridPatch::Doublets() {
    GridStars g(*this);
    Set       seeds;
    for (;;) {
        g.Build();
        Set            busy;
        std::set<Ring> unique;
        for (const auto& row : faces_) {
            unique.insert(GridStars::Canonical(row));
        }
        for (Index v = 0; v < g.fans_.size(); ++v) {
            if (g.neighbors_[v].size() != 2 || g.fans_[v].size() != 2 || busy.contains(v)) {
                continue;
            }
            const auto i = g.fans_[v][0], j = g.fans_[v][1];
            auto&      a = faces_[i];
            auto&      b = faces_[j];
            if (i == j || !GridStars::Simple(a, 4) || !GridStars::Simple(b, 4)) {
                continue;
            }
            const auto s = GridStars::Offset(a, v), t = GridStars::Offset(b, v);
            const auto left = a[(s + 3) % 4], right = a[(s + 1) % 4];
            if (left != b[(t + 1) % 4] || right != b[(t + 3) % 4]) {
                continue;
            }
            Ring row{a[(s + 2) % 4], left, b[(t + 2) % 4], right};
            if (!GridStars::Simple(row, 4) ||
                std::any_of(row.begin(), row.end(), [&](Index x) { return busy.contains(x); })) {
                continue;
            }
            if (glm::dot(g.Normal(a) + g.Normal(b), g.Normal(row)) <= 0 ||
                !unique.insert(GridStars::Canonical(row)).second) {
                continue;
            }
            busy.insert(row.begin(), row.end());
            busy.insert(v);
            seeds.insert(row.begin(), row.end());
            a = std::move(row);
            b.clear();
        }
        if (busy.empty()) {
            break;
        }
        std::erase_if(faces_, [](const Ring& row) { return row.empty(); });
    }
    Finish(seeds);
}
}
