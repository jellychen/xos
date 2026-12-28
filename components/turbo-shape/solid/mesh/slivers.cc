/**
 * @file slivers.cc
 * @brief Repairs narrow facets without flipping neighboring faces or collapsing a vertex link.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "rim.h"

#include <set>
#include <iterator>

namespace XOS::TS::Solid::Detail::Fit {

namespace {
/**
 * @brief Returns the triangle altitude along its longest side.
 * @param mesh Detached positions.
 * @param t Current triangle.
 * @param longest First longest side slot.
 * @param shortest First shortest side slot.
 * @return Height in mm.
 */
double Altitude(const MeshRepair& mesh, Triangle t, int& longest, int& shortest) {
    double lengths[3]{};
    longest = shortest = 0;
    for (int i = 0; i < 3; ++i) {
        lengths[i] = glm::distance(mesh.positions_[t[i]], mesh.positions_[t[(i + 1) % 3]]);
        if (lengths[i] > lengths[longest]) {
            longest = i;
        }
        if (lengths[i] < lengths[shortest]) {
            shortest = i;
        }
    }
    return lengths[longest] > 0. ? glm::length(Cross(mesh, t)) / lengths[longest] : 0.;
}

/**
 * @brief Refuses new thin triangles and orientation reversals.
 * @param mesh Vertex positions.
 * @param old Triangle before the edit.
 * @param made Candidate replacement.
 * @return True for an admissible replacement.
 */
bool Clean(const MeshRepair& mesh, Triangle old, Triangle made) {
    int longest, shortest;
    return glm::dot(Cross(mesh, old), Cross(mesh, made)) > 0. &&
           Altitude(mesh, made, longest, shortest) >= 1.e-4;
}

/**
 * @brief Verifies the link condition before merging a needle's shorter edge.
 * @param mesh Triangle buffer before a simultaneous pass.
 * @param around Incident triangle list per vertex.
 * @param touched Prior edits in this pass.
 * @param from Corner to remove.
 * @param to Surviving corner.
 * @return True for a two-face edge with no duplicate link or reversed facet.
 */
bool Contractible(
    const MeshRepair&                      mesh,
    const std::vector<std::vector<Index>>& around,
    const std::vector<bool>&               touched,
    Index                                  from,
    Index                                  to) {
    std::set<Pair>  links;
    std::set<Index> neighbors, common, opposite;
    for (auto vertex : {from, to}) {
        const auto other = vertex == from ? to : from;
        for (auto face : around[vertex]) {
            if (touched[face]) {
                return false;
            }
            const auto t = mesh.triangles_[face];
            const int  k = t.x == vertex ? 0 : t.y == vertex ? 1 : 2;
            const auto u = t[(k + 1) % 3], v = t[(k + 2) % 3];
            if (u == other || v == other) {
                opposite.insert(u == other ? v : u);
                continue;
            }
            if (!links.insert(Edge(u, v)).second) {
                return false;
            }
            if (vertex == from) {
                auto made = t;
                made[k]   = to;
                if (!Clean(mesh, t, made)) {
                    return false;
                }
                neighbors.insert(u);
                neighbors.insert(v);
            } else {
                for (auto p : {u, v}) {
                    if (neighbors.contains(p)) {
                        common.insert(p);
                    }
                }
            }
        }
    }
    for (auto v : opposite) {
        common.insert(v);
    }
    return opposite.size() == 2 && common == opposite;
}
}

/**
 * @brief Resolves cap slivers by flipping their long diagonal, needles by link-safe collapse.
 * @param mesh Detached repair buffer.
 * @param budget Cooperative cancellation and remaining trials.
 * @param reach Maximum displacement accumulated by each welded vertex.
 * @return False when cancellation or an invalid empty result prevents completion.
 */
bool Slivers(MeshRepair& mesh, Budget& budget, std::vector<double>& reach) {
    auto&       tris   = mesh.triangles_;
    const auto& points = mesh.positions_;
    for (int pass = 0; pass < 8; ++pass) {
        if (!budget.Allow()) {
            return false;
        }
        std::vector<Index> candidates;
        int                longest, shortest;
        for (Index i = 0; i < tris.size(); ++i) {
            if (Altitude(mesh, tris[i], longest, shortest) < 1.e-4) {
                candidates.push_back(i);
            }
        }
        if (candidates.empty()) {
            break;
        }
        if (reach.empty()) {
            reach.resize(points.size());
        }
        std::vector<std::vector<Index>> around(points.size());
        std::vector<bool>               touched(tris.size()), gone(tris.size());
        Occupancy                       uses, along, rename;
        for (Index i = 0; i < tris.size(); ++i) {
            const auto t = tris[i];
            for (int j = 0; j < 3; ++j) {
                const auto a = t[j], b = t[(j + 1) % 3];
                ++uses[Edge(a, b)];
                along[Directed(a, b)] = i;
                around[a].push_back(i);
            }
        }
        std::vector<Triangle> made;
        for (auto id : candidates) {
            if (touched[id]) {
                continue;
            }
            const auto t = tris[id];
            Altitude(mesh, t, longest, shortest);
            const auto x = t[shortest], y = t[(shortest + 1) % 3];
            const auto distance = glm::distance(points[x], points[y]);
            if (distance < .01) {
                const auto from = std::max(x, y), to = std::min(x, y);
                const auto far = reach[from] + distance;
                if (far > .01 || uses[Edge(from, to)] != 2) {
                    continue;
                }
                if (!budget.Allow(around[from].size() + around[to].size())) {
                    return false;
                }
                if (!Contractible(mesh, around, touched, from, to)) {
                    continue;
                }
                reach[to] = std::max(reach[to], far);
                for (auto corner : {from, to}) {
                    for (auto f : around[corner]) {
                        touched[f] = true;
                    }
                }
                rename[from] = to;
            } else {
                const auto a = t[longest], b = t[(longest + 1) % 3], c = t[(longest + 2) % 3];
                const auto it = along.find(Directed(b, a));
                if (it == along.end() || touched[it->second] || uses[Edge(a, b)] != 2) {
                    continue;
                }
                const auto other = tris[it->second];
                const auto d     = other.x != a && other.x != b   ? other.x
                                   : other.y != a && other.y != b ? other.y
                                                                  : other.z;
                if (d == c || uses.contains(Edge(c, d)) || !Clean(mesh, other, {b, c, d}) ||
                    !Clean(mesh, other, {c, a, d})) {
                    continue;
                }
                touched[id] = touched[it->second] = gone[id] = gone[it->second] = true;
                uses[Edge(c, d)]                                                = 2;
                made.emplace_back(b, c, d);
                made.emplace_back(c, a, d);
                ++mesh.report_.triangles_removed_;
            }
            ++mesh.report_.slivers_removed_;
        }
        if (made.empty() && rename.empty()) {
            break;
        }
        std::size_t out = 0;
        for (std::size_t i = 0; i < tris.size(); ++i) {
            if (gone[i]) {
                continue;
            }
            auto t = tris[i];
            for (int j = 0; j < 3; ++j) {
                const auto it = rename.find(t[j]);
                if (it != rename.end()) {
                    t[j] = it->second;
                }
            }
            if (t.x == t.y || t.y == t.z || t.z == t.x) {
                ++mesh.report_.triangles_removed_;
                continue;
            }
            tris[out++] = t;
        }
        tris.resize(out);
        tris.insert(tris.end(), made.begin(), made.end());
    }
    return !tris.empty();
}

}
