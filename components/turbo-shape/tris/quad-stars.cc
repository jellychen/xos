/**
 * @file quad-stars.cc
 * @brief Validates geometry and edge multiplicities for provisional grid contractions.
 */

#include "quad-stars.h"

#include <cmath>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {

/**
 * @brief Reuses the small vertex lists between rounds of contractions.
 */
void GridStars::Build() {
    const size_t n = patch_.points_.size();
    neighbors_.resize(n);
    fans_.resize(n);
    for (auto& row : neighbors_) {
        row.clear();
    }
    for (auto& row : fans_) {
        row.clear();
    }
    border_.assign(n, 0);
    sides_.clear();
    sides_.reserve(patch_.faces_.size() * 2);
    for (Index f = 0; f < patch_.faces_.size(); ++f) {
        const auto& row = patch_.faces_[f];
        for (size_t i = 0; i < row.size(); ++i) {
            const auto a = row[i], b = row[(i + 1) % row.size()];
            fans_[a].push_back(f);
            auto [it, added] = sides_.try_emplace(Key(a, b), Pair{f, UINT32_MAX});
            if (added) {
                neighbors_[a].push_back(b);
                neighbors_[b].push_back(a);
            } else if (it->second[1] == UINT32_MAX) {
                it->second[1] = f;
            } else {
                it->second[0] = UINT32_MAX;
            }
        }
    }
    for (const auto& [key, pair] : sides_) {
        if (pair[0] == UINT32_MAX || pair[1] == UINT32_MAX) {
            border_[Index(key)] = border_[key >> 32] = 1;
        }
    }
}

/**
 * @brief Orders potential edits consistently by the two endpoints.
 * @return All two-sided edges in increasing order.
 */
GridStars::Edges GridStars::Interior() const {
    Edges result;
    result.reserve(sides_.size());
    for (const auto& [key, pair] : sides_) {
        if (pair[0] != UINT32_MAX && pair[1] != UINT32_MAX) {
            result.push_back(key);
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}

/**
 * @brief Normalizes a cyclic, simple face for comparison.
 * @param row Input corners.
 * @return Canonical order independent of its starting point and winding.
 */
GridStars::Ring GridStars::Canonical(Ring row) {
    std::rotate(row.begin(), std::min_element(row.begin(), row.end()), row.end());
    if (row.size() > 2 && row.back() < row[1]) {
        std::reverse(row.begin() + 1, row.end());
    }
    return row;
}

/**
 * @brief Rejects repeated corners even when they are not adjacent.
 * @param row Input cell.
 * @param count Required size.
 * @return Whether the cell is simple.
 */
bool GridStars::Simple(const Ring& row, size_t count) {
    if (row.size() != count) {
        return false;
    }
    for (auto it = row.begin(); it != row.end(); ++it) {
        if (std::find(row.begin(), it, *it) != it) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Computes an area-weighted normal without introducing an artificial center.
 * @param row Cell indices.
 * @return Unnormalized polygon normal.
 */
Vec GridStars::Normal(const Ring& row) const {
    Vec         area(0);
    const auto& p = patch_.points_;
    for (size_t i = 2; i < row.size(); ++i) {
        area += glm::cross(p[row[i - 1]] - p[row[0]], p[row[i]] - p[row[0]]);
    }
    return area;
}

/**
 * @brief Computes the mean corner alignment penalty.
 * @param row Ordered polygon vertices.
 * @return Negative skew score.
 */
double GridStars::Quality(const Ring& row) const {
    double      value = 0;
    const auto& p     = patch_.points_;
    const auto  n     = row.size();
    for (size_t i = 0; i < n; ++i) {
        auto       a = p[row[(i + n - 1) % n]] - p[row[i]], b = p[row[(i + 1) % n]] - p[row[i]];
        const auto d = glm::length(a) * glm::length(b);
        if (d > 0) {
            value -= std::abs(glm::dot(a, b) / d);
        }
    }
    return value / n;
}

/**
 * @brief Checks an entire contraction on the incident cells before replacing their rings.
 * @param pairs Nonoverlapping pairs of vertices.
 * @param remove Disappearing cells.
 * @param shorten Surviving cells losing one corner.
 * @param seeds Centers of the eventual relaxation patch.
 * @param fresh Allocate a distinct position for a diagonal midpoint.
 * @return Whether the edit was applied.
 */
bool GridStars::Contract(
    const Edges& pairs,
    const Set&   remove,
    const Set&   shorten,
    Set&         seeds,
    bool         fresh) {
    std::unordered_map<Index, Index> redirect;
    std::unordered_map<Index, Vec>   mid;
    Set                              affected;
    auto&                            points = patch_.points_;
    auto&                            faces  = patch_.faces_;
    for (auto edge : pairs) {
        const Index a = Index(edge >> 32), b = Index(edge);
        const auto  dest = fresh ? Index(points.size() + mid.size()) : a;
        if (!redirect.emplace(a, dest).second || !redirect.emplace(b, dest).second) {
            return false;
        }
        mid[dest] = .5 * (points[a] + points[b]);
        for (auto v : {a, b}) {
            affected.insert(fans_[v].begin(), fans_[v].end());
        }
    }
    const auto         position = [&](Index v) { return mid.contains(v) ? mid.at(v) : points[v]; };
    std::set<Ring>     unique;
    GridPatch::EdgeMap counts;
    std::vector<std::pair<Index, Ring>> changes;
    for (auto f : affected) {
        const auto& row = faces[f];
        if (fresh && remove.contains(f)) {
            continue;
        }
        Ring replacement;
        for (auto v : row) {
            const auto u = redirect.contains(v) ? redirect.at(v) : v;
            if (replacement.empty() || replacement.back() != u) {
                replacement.push_back(u);
            }
        }
        if (replacement.size() > 1 && replacement.front() == replacement.back()) {
            replacement.pop_back();
        }
        if (remove.contains(f)) {
            if (replacement.size() > 2) {
                return false;
            }
            continue;
        }
        if (!Simple(replacement, row.size() - shorten.contains(f)) ||
            !unique.insert(Canonical(replacement)).second) {
            return false;
        }
        Vec        area(0);
        const auto origin = position(replacement[0]);
        for (size_t i = 0; i < replacement.size(); ++i) {
            auto a = replacement[i], b = replacement[(i + 1) % replacement.size()];
            if ((mid.contains(a) || mid.contains(b)) && ++counts[Key(a, b)] > 2) {
                return false;
            }
            if (i > 0 && i + 1 < replacement.size()) {
                area += glm::cross(position(a) - origin, position(b) - origin);
            }
        }
        if (!(glm::dot(area, Normal(row)) > 0)) {
            return false;
        }
        changes.emplace_back(f, std::move(replacement));
    }

    /*
     * Only accepted edits reach the incidence update. Retain global face
     * numbers until Finish so independent contractions can share this index.
     * A branching side stores no complete owner list and needs a full rebuild.
     */
    if (fresh) {
        points.resize(points.size() + mid.size());
        fans_.resize(points.size());
        neighbors_.resize(points.size());
        border_.resize(points.size());
    }
    Set  touched;
    bool rebuild = false;
    for (auto f : affected) {
        const auto& row = faces[f];
        for (size_t i = 0; i < row.size(); ++i) {
            const Index a = row[i], b = row[(i + 1) % row.size()];
            touched.insert(a);
            std::erase(fans_[a], f);
            auto it = sides_.find(Key(a, b));
            if (it == sides_.end() || it->second[0] == UINT32_MAX) {
                rebuild = true;
                continue;
            }
            auto& pair = it->second;
            if (pair[1] == UINT32_MAX) {
                sides_.erase(it);
                std::erase(neighbors_[a], b);
                std::erase(neighbors_[b], a);
            } else {
                pair = {pair[0] == f ? pair[1] : pair[0], UINT32_MAX};
            }
        }
    }
    for (const auto& [v, p] : mid) {
        points[v] = p;
        seeds.insert(v);
    }
    for (auto& [f, row] : changes) {
        for (size_t i = 0; i < row.size(); ++i) {
            const Index a = row[i], b = row[(i + 1) % row.size()];
            touched.insert(a);
            auto& fan = fans_[a];
            fan.insert(std::lower_bound(fan.begin(), fan.end(), f), f);
            const auto [it, added] = sides_.try_emplace(Key(a, b), Pair{f, UINT32_MAX});
            if (added) {
                neighbors_[a].push_back(b);
                neighbors_[b].push_back(a);
            } else if (it->second[1] == UINT32_MAX) {
                const auto other = it->second.front();
                it->second       = {std::min(other, f), std::max(other, f)};
            } else {
                rebuild = true;
            }
        }
        faces[f] = std::move(row);
    }
    for (auto f : remove) {
        faces[f].clear();
    }
    if (rebuild) {
        Build();
        return true;
    }
    for (auto v : touched) {
        border_[v] = std::any_of(neighbors_[v].begin(), neighbors_[v].end(), [&](Index u) {
            const auto& pair = sides_.at(Key(u, v));
            return pair[0] == UINT32_MAX || pair[1] == UINT32_MAX;
        });
    }
    return true;
}

/**
 * @brief Traverses an interior vertex fan from the first incident polygon.
 * @param v Source vertex index.
 * @return Full oriented fan or an empty ring.
 */
GridStars::Ring GridStars::Fan(Index v) const {
    if (border_[v] || fans_[v].empty() || fans_[v].size() != neighbors_[v].size()) {
        return {};
    }
    Ring result;
    auto f = fans_[v].front();
    do {
        if (result.size() >= fans_[v].size()) {
            return {};
        }
        result.push_back(f);
        const auto& row = patch_.faces_[f];
        const auto  i   = Offset(row, v);
        if (i >= row.size() || !Simple(row, row.size())) {
            return {};
        }
        const auto it = sides_.find(Key(v, row[(i + 1) % row.size()]));
        if (it == sides_.end()) {
            return {};
        }
        const auto [a, b] = it->second;
        if (a == UINT32_MAX || b == UINT32_MAX) {
            return {};
        }
        f = f == a ? b : a;
    } while (f != result.front());
    return result.size() == fans_[v].size() ? result : Ring{};
}

/**
 * @brief Cancels opposing sides and checks that the remainder is a single cycle.
 * @param cells Patch polygon numbers.
 * @param start Requested starting vertex or the invalid index.
 * @param hidden Output canceled edge pairs.
 * @return Ring in polygon winding order.
 */
GridStars::Ring GridStars::Boundary(const Ring& cells, Index start, Edges& hidden) const {
    hidden.clear();
    std::set<uint64_t> arcs;
    for (auto f : cells) {
        const auto& row = patch_.faces_[f];
        for (size_t i = 0; i < row.size(); ++i) {
            arcs.insert(GridPatch::Side(row[i], row[(i + 1) % row.size()]));
        }
    }
    std::unordered_map<Index, Index> next;
    for (auto arc : arcs) {
        const Index a = Index(arc >> 32), b = Index(arc);
        if (arcs.contains(GridPatch::Side(b, a))) {
            if (a < b) {
                hidden.push_back(arc);
            }
        } else {
            if (!next.emplace(a, b).second) {
                return {};
            }
            if (start == UINT32_MAX) {
                start = a;
            }
        }
    }
    Ring  result;
    Index v = start;
    while (next.contains(v)) {
        result.push_back(v);
        const auto u = next.at(v);
        next.erase(v);
        v = u;
    }
    if (v != start || !next.empty()) {
        return {};
    }
    return result;
}
}
