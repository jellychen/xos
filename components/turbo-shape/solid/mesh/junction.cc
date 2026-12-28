/**
 * @file junction.cc
 * @brief Splits T-junctions and ranks competing facets at crowded source edges.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "rim.h"

#include <array>
#include <cmath>
#include <map>
#include <glm/common.hpp>

namespace XOS::TS::Solid::Detail::Fit {

namespace {
using Cell = std::array<std::int64_t, 3>;

/**
 * @brief Weld tolerance shared with repair of open junctions in mm.
 */
constexpr double kCorner = 1.e-3;

/**
 * @brief Locates corners lying on a longer open edge in up to three passes.
 * @param mesh Source sheets with duplicates removed.
 * @param budget Remaining trial count.
 * @return False if the work limit or cooperative stop was reached.
 */
bool Split(MeshRepair& mesh, Budget& budget) {
    auto&       tris   = mesh.triangles_;
    const auto& points = mesh.positions_;
    for (int pass = 0; pass < 3; ++pass) {
        Occupancy count;
        count.reserve(2 * tris.size());
        for (auto t : tris) {
            for (int k = 0; k < 3; ++k) {
                ++count[Edge(t[k], t[(k + 1) % 3])];
            }
        }
        double            length = 0.;
        std::size_t       edges  = 0;
        std::vector<bool> open(points.size());
        for (auto t : tris) {
            for (int k = 0; k < 3; ++k) {
                const auto a = t[k], b = t[(k + 1) % 3];
                if (count.at(Edge(a, b)) == 1) {
                    open[a] = open[b] = true;
                    length += glm::distance(points[a], points[b]);
                    ++edges;
                }
            }
        }
        if (!edges) {
            return true;
        }
        const auto width = std::max(length / double(edges), kCorner * 4.);
        const auto cell  = [&](Point p) {
            const auto v = glm::floor(p / width);
            return Cell{std::int64_t(v.x), std::int64_t(v.y), std::int64_t(v.z)};
        };
        std::map<Cell, std::vector<Index>> grid;
        std::vector<Index>                 corners;
        for (Index i = 0; i < points.size(); ++i) {
            if (open[i]) {
                grid[cell(points[i])].push_back(i);
                corners.push_back(i);
            }
        }
        std::vector<Triangle> next;
        next.reserve(tris.size());
        std::vector<std::pair<double, Index>> hits;
        const auto                            before = mesh.report_.edges_split_;
        for (auto t : tris) {
            bool cut = false;
            for (int k = 0; k < 3 && !cut; ++k) {
                const auto a = t[k], b = t[(k + 1) % 3], apex = t[(k + 2) % 3];
                if (count.at(Edge(a, b)) != 1) {
                    continue;
                }
                const auto p = points[a], q = points[b], d = q - p;
                const auto span = glm::dot(d, d), margin = kCorner / std::sqrt(span);
                const auto low    = cell(glm::min(p, q) - kCorner),
                           high   = cell(glm::max(p, q) + kCorner);
                const auto volume = double(high[0] - low[0] + 1) * double(high[1] - low[1] + 1) *
                                    double(high[2] - low[2] + 1);
                hits.clear();
                const auto test = [&](const std::vector<Index>& ids) {
                    if (!budget.Allow(ids.size())) {
                        return false;
                    }
                    for (auto id : ids) {
                        if (id == a || id == b || id == apex) {
                            continue;
                        }
                        const auto v   = points[id] - p;
                        const auto s   = glm::dot(v, d) / span;
                        const auto off = v - d * s;
                        if (s > margin && s < 1. - margin &&
                            glm::dot(off, off) <= kCorner * kCorner) {
                            hits.emplace_back(s, id);
                        }
                    }
                    return true;
                };
                if (volume > 4096.) {
                    if (!test(corners)) {
                        return false;
                    }
                } else {
                    for (auto i = low[0]; i <= high[0]; ++i) {
                        for (auto j = low[1]; j <= high[1]; ++j) {
                            for (auto l = low[2]; l <= high[2]; ++l) {
                                const auto entry = grid.find({i, j, l});
                                if (entry != grid.end() && !test(entry->second)) {
                                    return false;
                                }
                            }
                        }
                    }
                }
                if (hits.empty()) {
                    continue;
                }
                std::sort(hits.begin(), hits.end());
                hits.emplace_back(1., b);
                auto  from = a;
                Index most = 0;
                for (auto h : hits) {
                    most = std::max(most, count[Edge(from, h.second)]);
                    from = h.second;
                }
                if (most != 1) {
                    continue;
                }
                from = a;
                if (next.size() + hits.size() > 1000000) {
                    return false;
                }
                for (auto h : hits) {
                    next.emplace_back(from, h.second, apex);
                    from = h.second;
                }
                ++mesh.report_.edges_split_;
                cut = true;
            }
            if (!cut) {
                next.push_back(t);
            }
        }
        if (before == mesh.report_.edges_split_) {
            break;
        }
        tris.swap(next);
        if (tris.size() > 1000000) {
            return false;
        }
    }
    return true;
}
}

/**
 * @brief Keeps the most strongly supported opposite pair, breaking ties by least bend.
 * @param mesh Input after stable duplicate cancellation.
 * @param budget Shared limits for edge and rim comparisons.
 * @return False for inconsistent winding, cancellation or excessive work.
 */
bool Junctions(MeshRepair& mesh, Budget& budget) {
    auto& tris = mesh.triangles_;
    if (!Split(mesh, budget) || !budget.Allow() || Orient(mesh, false).empty()) {
        return false;
    }
    const auto                                       sides = Sides(tris);
    std::vector<unsigned char>                       support(tris.size());
    std::vector<bool>                                gone(tris.size());
    std::vector<std::pair<std::size_t, std::size_t>> crowded;
    for (std::size_t i = 0, j; i < sides.size(); i = j) {
        j = i + 1;
        while (j < sides.size() && sides[i].edge_ == sides[j].edge_) {
            ++j;
        }
        if (j - i == 2) {
            ++support[sides[i].use_ / 3];
            ++support[sides[i + 1].use_ / 3];
        }
        if (j - i > 2) {
            crowded.emplace_back(i, j);
        }
    }
    if (crowded.empty()) {
        return true;
    }
    for (auto [i, end] : crowded) {
        std::array<std::vector<Index>, 2> best;
        std::size_t                       live = 0;
        for (auto j = i; j < end; ++j) {
            const auto use = sides[j].use_, id = use / 3, k = use % 3;
            if (gone[id]) {
                continue;
            }
            ++live;
            auto& list = best[tris[id][k] > tris[id][(k + 1) % 3]];
            if (!list.empty() && support[id] > support[list.front()]) {
                list.clear();
            }
            if (list.empty() || support[id] == support[list.front()]) {
                list.push_back(id);
            }
        }
        if (live <= 2) {
            continue;
        }
        if (!budget.Allow(best[0].size() * best[1].size())) {
            return false;
        }
        auto left          = best[0].empty() ? kNone : best[0].front(),
             right         = best[1].empty() ? kNone : best[1].front();
        double      high   = -2.;
        std::size_t checks = 0;
        for (auto a : best[0]) {
            const auto n = Unit(Cross(mesh, tris[a]));
            for (auto b : best[1]) {
                if ((++checks & 65535u) == 0 && !budget.Allow()) {
                    return false;
                }
                const auto   m = Unit(Cross(mesh, tris[b]));
                const double score =
                    n == Point{} || m == Point{} ? 1. : std::clamp(glm::dot(n, m), -1., 1.);
                if (score > high) {
                    high  = score;
                    left  = a;
                    right = b;
                }
            }
        }
        for (auto j = i; j < end; ++j) {
            const auto id = sides[j].use_ / 3;
            if (id != left && id != right) {
                gone[id] = true;
            }
        }
    }
    std::size_t out = 0;
    for (std::size_t i = 0; i < tris.size(); ++i) {
        if (!gone[i]) {
            tris[out++] = tris[i];
        }
    }
    mesh.report_.facets_unhooked_ += tris.size() - out;
    mesh.report_.triangles_removed_ += tris.size() - out;
    tris.resize(out);
    return !Orient(mesh, false).empty();
}

}
