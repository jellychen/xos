/**
 * @file fill.cc
 * @brief Traces reverse boundary cycles and checks cap occupancy before changing detached
 * triangles.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "rim.h"

#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <set>

namespace XOS::TS::Solid::Detail::Fit {

namespace {
using Key = std::array<Index, 3>;

/**
 * @brief Ignores winding for the duplicate-fill test.
 * @param t Indexed triangle.
 * @return Its sorted corners.
 */
Key Canonical(Triangle t) {
    Key key{t.x, t.y, t.z};
    std::sort(key.begin(), key.end());
    return key;
}

/**
 * @brief Checks a component for zero thickness at the precision of its coordinates.
 * @param mesh Original indexed positions and provisional caps.
 * @param group Connected facet identifiers.
 * @return Per-component flags for planar sheets.
 */
std::vector<bool> Flat(const MeshRepair& mesh, const std::vector<Index>& group) {
    const auto          count = *std::max_element(group.begin(), group.end()) + 1;
    std::vector<double> largest(count);
    std::vector<Point>  normal(count), origin(count);
    for (std::size_t i = 0; i < group.size(); ++i) {
        const auto t    = mesh.triangles_[i];
        const auto area = Cross(mesh, t);
        const auto g    = group[i];
        if (glm::dot(area, area) > largest[g]) {
            largest[g] = glm::dot(area, area);
            normal[g]  = Unit(area);
            origin[g]  = mesh.positions_[t.x];
        }
    }
    std::vector<bool> flat(count, true);
    for (std::size_t i = 0; i < group.size(); ++i) {
        const auto g = group[i];
        if (!flat[g]) {
            continue;
        }
        for (int k = 0; k < 3; ++k) {
            const auto p      = mesh.positions_[mesh.triangles_[i][k]];
            const auto d      = p - origin[g];
            double     extent = glm::length(d);
            for (int j = 0; j < 3; ++j) {
                extent = std::max({extent, std::abs(p[j]), std::abs(origin[g][j])});
            }
            if (std::abs(glm::dot(d, normal[g])) >
                8. * std::numeric_limits<double>::epsilon() * extent) {
                flat[g] = false;
                break;
            }
        }
    }
    return flat;
}
}

/**
 * @brief Commits only caps whose diagonals do not overuse existing edges.
 * @param mesh Oriented detached sheets.
 * @param budget Shared cancellation and work allowance.
 * @return False on invalid input or interruption.
 */
bool Fill(MeshRepair& mesh, Budget& budget) {
    auto&                               tris   = mesh.triangles_;
    const auto                          before = tris.size();
    Occupancy                           used;
    std::map<Index, std::vector<Index>> onward;
    std::unordered_map<Pair, Point>     normals;
    used.reserve(before * 2);
    for (auto t : tris) {
        for (int k = 0; k < 3; ++k) {
            ++used[Edge(t[k], t[(k + 1) % 3])];
        }
    }
    for (auto t : tris) {
        for (int k = 0; k < 3; ++k) {
            const auto a = t[k], b = t[(k + 1) % 3];
            if (used.at(Edge(a, b)) == 1) {
                onward[b].push_back(a);
                normals.emplace(Directed(b, a), Unit(Cross(mesh, t)));
            }
        }
    }
    if (onward.empty()) {
        return true;
    }
    std::set<Key> existing;
    for (auto t : tris) {
        existing.insert(Canonical(t));
    }

    std::vector<std::size_t> ends;
    std::vector<Index>       path;
    std::vector<Index>       depth(mesh.positions_.size(), kNone);
    for (auto& [start, exits] : onward) {
        while (!exits.empty()) {
            path.assign(1, start);
            depth[start] = 0;
            while (!path.empty()) {
                auto at = onward.find(path.back());
                if (at == onward.end() || at->second.empty()) {
                    break;
                }
                const auto to = at->second.back();
                at->second.pop_back();
                if (depth[to] == kNone) {
                    depth[to] = Index(path.size());
                    path.push_back(to);
                    continue;
                }
                const auto         begin = depth[to];
                const auto         ring  = std::span<const Index>(path).subspan(begin);
                std::vector<Point> rim;
                rim.reserve(ring.size());
                for (std::size_t i = 0; i < ring.size(); ++i) {
                    depth[ring[i]] = kNone;
                    rim.push_back(normals.at(Directed(ring[i], ring[(i + 1) % ring.size()])));
                }
                depth[to] = begin;
                if (ring.size() >= 3) {
                    if (!budget.Allow()) {
                        return false;
                    }
                    auto cap = Cap(mesh, ring, rim, used, budget);
                    if (!cap) {
                        return false;
                    }
                    Occupancy added;
                    bool      ok = !cap->empty();
                    for (auto t : *cap) {
                        if (existing.contains(Canonical(t)) || Unit(Cross(mesh, t)) == Point{}) {
                            ok = false;
                            break;
                        }
                        for (int j = 0; j < 3; ++j) {
                            const auto edge = Edge(t[j], t[(j + 1) % 3]);
                            const auto use  = used.find(edge);
                            if (++added[edge] + (use == used.end() ? 0 : use->second) > 2) {
                                ok = false;
                            }
                        }
                    }
                    if (ok) {
                        for (auto [key, count] : added) {
                            used[key] += count;
                        }
                        tris.insert(tris.end(), cap->begin(), cap->end());
                        ends.push_back(tris.size());
                    }
                }
                path.resize(begin + 1);
            }
            for (auto id : path) {
                depth[id] = kNone;
            }
        }
    }
    if (ends.empty()) {
        return true;
    }
    const auto group = Orient(mesh, false);
    if (group.empty()) {
        return false;
    }
    const auto flat = Flat(mesh, group);
    auto       out = before, first = before;
    for (auto end : ends) {
        if (flat[group[first]]) {
            ++mesh.report_.sheets_left_open_;
        } else {
            ++mesh.report_.holes_filled_;
            for (auto i = first; i < end; ++i) {
                tris[out++] = tris[i];
            }
        }
        first = end;
    }
    mesh.report_.triangles_added_ += out - before;
    tris.resize(out);
    return true;
}

}
