/**
 * @file repair.cc
 * @brief Runs source-mesh repair on a private copy with cancellation and strict closed-shell
 * checks.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "rim.h"
#include "shells.h"

#include "solid/topo/shell-audit.h"

#include <array>
#include <cmath>
#include <map>
#include <numeric>

namespace XOS::TS::Solid {

namespace Detail::Fit {
namespace {

/**
 * @brief Counts incomplete edges and optionally discards open fragments under one percent.
 * @param mesh Detached triangle buffers.
 * @param group Component number per triangle.
 * @return True if triangles were removed and edge counts need recomputation.
 */
bool Debris(MeshRepair& mesh, std::span<const Index> group) {
    auto& tris         = mesh.triangles_;
    auto& report       = mesh.report_;
    report.open_edges_ = report.crowded_edges_ = 0;
    std::vector<bool> open(*std::max_element(group.begin(), group.end()) + 1);
    const auto        sides = Sides(tris);
    for (std::size_t i = 0, j; i < sides.size(); i = j) {
        j = i + 1;
        while (j < sides.size() && sides[i].edge_ == sides[j].edge_) {
            ++j;
        }
        if (j - i == 2) {
            continue;
        }
        if (j - i == 1) {
            ++report.open_edges_;
        } else {
            ++report.crowded_edges_;
        }
        for (auto p = i; p < j; ++p) {
            open[group[sides[p].use_ / 3]] = true;
        }
    }
    if (report.Closed() || report.sheets_left_open_ || open.size() == 1) {
        return false;
    }
    std::vector<double> area(open.size());
    for (std::size_t i = 0; i < tris.size(); ++i) {
        area[group[i]] += glm::length(Cross(mesh, tris[i])) * .5;
    }
    const double limit = .01 * std::accumulate(area.begin(), area.end(), 0.);
    std::size_t  small = 0;
    for (std::size_t i = 0; i < open.size(); ++i) {
        open[i] = open[i] && area[i] < limit;
        small += open[i];
    }
    if (!small || small == open.size()) {
        return false;
    }
    report.pieces_removed_ += small;
    std::size_t out = 0;
    for (std::size_t i = 0; i < tris.size(); ++i) {
        if (!open[group[i]]) {
            tris[out++] = tris[i];
        }
    }
    report.triangles_removed_ += tris.size() - out;
    tris.resize(out);
    return true;
}

/**
 * @brief Verifies one open chain or one cycle per used vertex of a partial repair.
 * @details The link of vertex a contains the arc b to c for each oriented triangle
 * (a,b,c). Scratch entries are cleared while walking the link, including its last
 * endpoint. A separate cycle attached to a boundary vertex must not be overlooked.
 * @param mesh Consistently oriented triangles without crowded sides.
 * @return False for branching or disconnected vertex links.
 */
bool OpenFans(const MeshRepair& mesh) {
    const auto&        tris  = mesh.triangles_;
    const auto         count = mesh.positions_.size();
    std::vector<Index> head(count, kNone), next(3 * tris.size());
    for (Index i = 0; i < tris.size(); ++i) {
        for (Index j = 0; j < 3; ++j) {
            const auto v    = tris[i][j];
            next[3 * i + j] = head[v];
            head[v]         = 3 * i + j;
        }
    }
    std::vector<Index> successor(count, kNone), incoming(count, kNone);
    for (Index v = 0; v < count; ++v) {
        if (head[v] == kNone) {
            continue;
        }
        Index size = 0;
        for (auto i = head[v]; i != kNone; i = next[i]) {
            const auto t = tris[i / 3];
            const auto b = t[(i + 1) % 3], c = t[(i + 2) % 3];
            if (successor[b] != kNone || incoming[c] == v) {
                return false;
            }
            successor[b] = c;
            incoming[c]  = v;
            ++size;
        }
        Index first = kNone;
        for (auto i = head[v]; i != kNone; i = next[i]) {
            const auto b = tris[i / 3][(i + 1) % 3];
            if (incoming[b] != v) {
                if (first != kNone) {
                    return false;
                }
                first = b;
            }
        }
        auto current = first == kNone ? tris[head[v] / 3][(head[v] + 1) % 3] : first;
        for (Index j = 0; j < size; ++j) {
            if (successor[current] == kNone) {
                return false;
            }
            const auto after   = successor[current];
            successor[current] = kNone;
            current            = after;
        }
    }
    return true;
}

/**
 * @brief Keeps an already closed thin part intact if welding would collapse its facets.
 * @param points Unmodified source coordinates.
 * @param triangles Original indexed triangles.
 * @param budget Shared cancellation state.
 * @return An outward, separated shell set or no value when not a valid closed source.
 */
std::optional<MeshRepair>
Preserve(std::span<const Point> points, std::span<const Triangle> triangles, Budget& budget) {
    MeshRepair         mesh;
    std::vector<Index> remap(points.size(), kNone);
    mesh.triangles_.assign(triangles.begin(), triangles.end());
    for (auto& t : mesh.triangles_) {
        if (t.x == t.y || t.y == t.z || t.z == t.x) {
            return std::nullopt;
        }
        for (int k = 0; k < 3; ++k) {
            const auto i = t[k];
            if (remap[i] == kNone) {
                remap[i] = Index(mesh.positions_.size());
                mesh.positions_.push_back(points[i]);
            }
            t[k] = remap[i];
        }
    }
    auto groups = Orient(mesh, true);
    if (!Separate(mesh, std::move(groups), budget) || !budget.Allow()) {
        return std::nullopt;
    }
    mesh.report_.triangles_before_ = mesh.report_.triangles_after_ = triangles.size();
    return mesh;
}
}
}

/**
 * @brief Runs the repair sequence with no changes to the source or its history.
 * @param positions Model vertices in mm.
 * @param triangles Candidate triangles.
 * @param stop Optional synchronous stop callback.
 * @return Detached diagnostic buffers or no value on invalid input or cancellation.
 */
std::optional<MeshRepair> RepairMesh(
    std::span<const glm::dvec3>  positions,
    std::span<const glm::uvec3>  triangles,
    const std::function<bool()>& stop) {
    namespace Fit = Detail::Fit;
    Fit::Budget         budget{stop};
    MeshRepair          mesh;
    std::vector<double> reach;
    if (!budget.Allow() || !Fit::Weld(mesh, positions, triangles, 0., &reach) || !budget.Allow()) {
        return std::nullopt;
    }
    if (mesh.report_.triangles_removed_ != 0 && mesh.positions_.size() < positions.size()) {
        if (auto intact = Fit::Preserve(positions, triangles, budget)) {
            return intact;
        }
    }
    const auto source = mesh.triangles_;
    /*
     * A paired sheet of at least four triangles cannot contain a repeated facet.
     * In this case there is no boundary or crowded side on which a split, a cap
     * or debris removal can act. The fan and contact checks still run below.
     */
    auto groups = Fit::Orient(mesh, true);
    if (!groups.empty()) {
        std::vector<std::size_t> sizes(*std::max_element(groups.begin(), groups.end()) + 1);
        for (auto g : groups) {
            ++sizes[g];
        }
        if (*std::min_element(sizes.begin(), sizes.end()) < 4) {
            groups.clear();
        }
    }
    if (groups.empty()) {
        mesh.triangles_ = source;
        Fit::DropCopies(mesh, true);
        if (mesh.triangles_.empty() || !budget.Allow() || !Fit::Junctions(mesh, budget) ||
            !budget.Allow() || !Fit::Fill(mesh, budget) || !budget.Allow()) {
            return std::nullopt;
        }
        groups = Fit::Orient(mesh, false);
        if (groups.empty()) {
            return std::nullopt;
        }
        Fit::Debris(mesh, groups);
    }
    if (!mesh.report_.sheets_left_open_ && !Fit::Slivers(mesh, budget, reach)) {
        return std::nullopt;
    }
    if (mesh.report_.slivers_removed_ || mesh.report_.pieces_removed_) {
        groups = Fit::Orient(mesh, false);
        if (groups.empty() || Fit::Debris(mesh, groups)) {
            return std::nullopt;
        }
    }
    for (auto t : mesh.triangles_) {
        if (!(glm::length(Fit::Cross(mesh, t)) > 0.)) {
            return std::nullopt;
        }
    }
    if (mesh.report_.Closed()) {
        auto shells = Fit::Separate(mesh, std::move(groups), budget);
        if (!shells) {
            return std::nullopt;
        }
        if (shells->parts_.size() > 1) {
            /*
             * Source winding is authoritative for a positive shell. Negative shells
             * inside a material region keep the reversed cavity orientation.
             */
            const auto key = [](Fit::Triangle t) {
                if (t.x < t.y && t.x < t.z) {
                    return Fit::Directed(t.x, t.y);
                }
                if (t.y < t.z) {
                    return Fit::Directed(t.y, t.z);
                }
                return Fit::Directed(t.z, t.x);
            };
            std::map<std::array<Fit::Index, 3>, Fit::Pair> ways;
            const auto                                     ordered = [](Fit::Triangle t) {
                std::array ids{t.x, t.y, t.z};
                std::sort(ids.begin(), ids.end());
                return ids;
            };
            for (auto t : source) {
                ways.try_emplace(ordered(t), key(t));
            }
            std::vector<int> votes(shells->parts_.size());
            for (std::size_t i = 0; i < mesh.triangles_.size(); ++i) {
                const auto t = mesh.triangles_[i];
                const auto w = ways.find(ordered(t));
                if (w != ways.end()) {
                    votes[shells->group_[i]] += w->second == key(t) ? 1 : -1;
                }
            }
            for (std::size_t i = 0; i < mesh.triangles_.size(); ++i) {
                const auto g = shells->group_[i];
                auto&      t = mesh.triangles_[i];
                if ((shells->depth_[g] & 1u) && votes[g] <= 0) {
                    std::swap(t.y, t.z);
                }
            }
        }
    } else if (
        mesh.report_.crowded_edges_ || !Fit::OpenFans(mesh) ||
        !Detail::SeparatedShell(mesh.positions_, mesh.triangles_, {}, 1.e-12)) {
        return std::nullopt;
    }
    if (!budget.Allow()) {
        return std::nullopt;
    }
    mesh.report_.triangles_after_ = mesh.triangles_.size();
    return mesh;
}

}
