/**
 * @file quad-defects.cc
 * @brief Cancels opposite quarter-turn defects within overlapping dual-graph neighborhoods.
 */

#include "quad-atlas.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <unordered_set>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {
namespace {
constexpr double kTurn     = std::numbers::pi / 2;
constexpr Index  kDistance = 6;
using Pair                 = std::array<Index, 3>;

/**
 * @brief Tracks the connection and reuses traversal buffers for local cancellation trials.
 */
struct Defects {
    /**
     * @brief Topology, reference axes, angular coordinates and edge transport in radians.
     */
    const Atlas&        atlas_;
    const Field&        m_;
    std::vector<Vec>    axis_;
    std::vector<double> angle_, transport_, length_;

    /**
     * @brief Integer connection changes, dual distances, region flags and primal predecessors.
     */
    std::vector<int>           turns_;
    std::vector<Index>         distance_, previous_;
    std::vector<unsigned char> region_, movable_;

    /**
     * @brief Allocates the fixed local frames and dual edge weights.
     * @param atlas Island with a field of quarter-turn equivalent directions.
     */
    explicit Defects(const Atlas& atlas)
        : atlas_(atlas),
          m_(atlas.mesh_),
          axis_(m_.normals_.size()),
          angle_(axis_.size()),
          transport_(m_.corners_.size()),
          length_(transport_.size()),
          turns_(transport_.size()),
          distance_(axis_.size(), UINT32_MAX),
          previous_(m_.points_.size(), UINT32_MAX),
          region_(axis_.size()),
          movable_(axis_.size()) {
        const auto direction = [&](Index f, Vec d) {
            return std::atan2(
                glm::dot(d, glm::cross(m_.normals_[f], axis_[f])), glm::dot(d, axis_[f]));
        };
        for (Index f = 0; f < axis_.size(); ++f) {
            axis_[f]  = glm::normalize(atlas.Edge(3 * f));
            angle_[f] = direction(f, m_.directions_[f]);
        }
        for (Index e = 0; e < transport_.size(); ++e) {
            const auto d  = atlas.Edge(e);
            length_[e]    = glm::length(d);
            transport_[e] = direction(m_.twin_[e] / 3, d) - direction(e / 3, d);
        }
    }

    /**
     * @brief Computes the integer mismatch before wrapping to four sectors.
     * @param e Outgoing halfedge.
     * @return Signed jump in quarter turns.
     */
    [[nodiscard]] int Jump(Index e) const {
        return int(std::round((angle_[m_.twin_[e] / 3] - angle_[e / 3] - transport_[e]) / kTurn));
    }

    /**
     * @brief Measures discrete holonomy on a closed fan.
     * @param v Vertex number.
     * @return Charge modulo four.
     */
    [[nodiscard]] int Charge(Index v) const {
        int sum = 0;
        for (auto e : atlas_.fans_[v]) {
            sum = (sum + Jump(e)) % 4;
        }
        return (sum + 4) % 4;
    }

    /**
     * @brief Grows simultaneous fronts from the cones in the dual graph.
     * @param charge Vertex charges, with zero for regular vertices.
     * @return Opposite pairs ordered by the distance between their fans.
     */
    [[nodiscard]] std::vector<Pair> Pairs(std::span<const int> charge) {
        std::vector<Index>           owner(axis_.size(), UINT32_MAX), queue;
        std::unordered_set<uint64_t> seen;
        std::vector<Pair>            pairs;
        const auto                   meet = [&](Index v, Index u, Index distance) {
            if (v != u && distance <= kDistance && (charge[v] + charge[u]) % 4 == 0 &&
                seen.insert(Key(u, v)).second) {
                pairs.push_back({std::min(v, u), std::max(v, u), distance});
            }
        };
        for (Index v = 0; v < charge.size(); ++v) {
            if (!charge[v]) {
                continue;
            }
            const auto start = atlas_.fans_[v].front();
            auto       e     = start;
            do {
                const auto f = e / 3;
                if (owner[f] != UINT32_MAX) {
                    meet(owner[f], v, 0);
                } else {
                    owner[f]     = v;
                    distance_[f] = 0;
                    queue.push_back(f);
                }
                e = Next(m_.twin_[e]);
            } while (e != start);
        }
        for (size_t i = 0; i < queue.size(); ++i) {
            const auto f = queue[i];
            for (Index e = 3 * f; e < 3 * f + 3; ++e) {
                const auto g = m_.twin_[e] / 3;
                if (owner[g] != UINT32_MAX) {
                    meet(owner[f], owner[g], distance_[f] + distance_[g]);
                } else if (distance_[f] < kDistance) {
                    distance_[g] = distance_[f] + 1;
                    owner[g]     = owner[f];
                    queue.push_back(g);
                }
            }
        }
        for (auto f : queue) {
            distance_[f] = UINT32_MAX;
        }
        std::sort(
            pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) { return a[2] < b[2]; });
        return pairs;
    }

    /**
     * @brief Marks faces reachable within a fixed number of dual edges.
     * @param v Center vertex.
     * @param radius Maximum face distance from the incident fan.
     * @param bit Marker for the current end of the pair.
     * @return Visited faces used to clear the local markers.
     */
    [[nodiscard]] std::vector<Index> Ball(Index v, Index radius, unsigned char bit) {
        std::vector<Index> queue;
        for (auto e : atlas_.fans_[v]) {
            distance_[e / 3] = 0;
            queue.push_back(e / 3);
        }
        for (size_t i = 0; i < queue.size(); ++i) {
            const auto f = queue[i];
            region_[f] |= bit;
            if (distance_[f] >= radius) {
                continue;
            }
            for (Index e = 3 * f; e < 3 * f + 3; ++e) {
                auto g = m_.twin_[e] / 3;
                if (distance_[g] == UINT32_MAX) {
                    queue.push_back(g);
                    distance_[g] = distance_[f] + 1;
                }
            }
        }
        for (auto f : queue) {
            distance_[f] = UINT32_MAX;
        }
        return queue;
    }

    /**
     * @brief Transfers charge across a shortest path of edges with two free adjacent faces.
     * @param a Start of the path.
     * @param b Opposite cone.
     * @return Whether a path inside the shared region was found.
     */
    bool Transfer(Index a, Index b) {
        const auto inside = [&](Index v) {
            const auto& corners = atlas_.fans_[v];
            return std::all_of(
                corners.begin(), corners.end(), [&](Index e) { return region_[e / 3] == 3; });
        };
        if (!inside(a) || !inside(b)) {
            return false;
        }
        std::vector<Index> queue{a};
        previous_[a] = 0;
        for (size_t i = 0; i < queue.size() && previous_[b] == UINT32_MAX; ++i) {
            for (auto e : atlas_.fans_[queue[i]]) {
                const auto v = m_.corners_[Next(e)];
                if (previous_[v] == UINT32_MAX && movable_[e / 3] && movable_[m_.twin_[e] / 3] &&
                    inside(v)) {
                    previous_[v] = e;
                    queue.push_back(v);
                }
            }
        }
        const bool found = previous_[b] != UINT32_MAX;
        if (found) {
            const int charge = (Charge(a) + 1) % 4 - 1;
            for (Index v = b; v != a;) {
                const auto e = previous_[v];
                turns_[e] -= charge;
                turns_[m_.twin_[e]] += charge;
                v = m_.corners_[e];
            }
        }
        for (auto v : queue) {
            previous_[v] = UINT32_MAX;
        }
        return found;
    }

    /**
     * @brief Solves the new angular connection and rolls back any residual defects at the ends.
     * @param pair Endpoints and dual separation.
     * @return True when the region loses at least two singularities.
     */
    bool Cancel(Pair pair) {
        const auto [a, b, hops]   = pair;
        const auto         radius = hops + 6;
        const auto         left = Ball(a, radius, 1), right = Ball(b, radius, 2);
        std::vector<Index> faces, vertices;
        for (auto f : left) {
            if (region_[f] != 3) {
                continue;
            }
            bool free = true;
            for (Index e = 3 * f; e < 3 * f + 3; ++e) {
                vertices.push_back(m_.corners_[e]);
                turns_[e] = Jump(e);
                if (atlas_.angles_[e] >= atlas_.sharp_ || region_[m_.twin_[e] / 3] != 3) {
                    free = false;
                }
            }
            if (free) {
                faces.push_back(f);
                movable_[f] = 1;
            }
        }
        const bool path = Transfer(a, b);
        for (auto f : left) {
            region_[f] = movable_[f] = 0;
        }
        for (auto f : right) {
            region_[f] = 0;
        }
        if (!path) {
            return false;
        }

        /*
         * Solve the lifted angles with the outer ring fixed. Only vertices
         * incident on the changed region need their winding recomputed.
         */
        std::sort(vertices.begin(), vertices.end());
        vertices.erase(std::unique(vertices.begin(), vertices.end()), vertices.end());
        const auto count = [&]() {
            return std::count_if(
                vertices.begin(), vertices.end(), [&](Index v) { return Charge(v) != 0; });
        };
        const auto initial = count();
        std::sort(faces.begin(), faces.end());
        std::vector<double> saved;
        for (auto f : faces) {
            saved.push_back(angle_[f]);
        }
        const auto steps = std::max(256u, 40 * radius * radius);
        for (Index step = 0; step < steps; ++step) {
            double residual = 0;
            for (auto f : faces) {
                double sum = 0, total = 0;
                for (Index e = 3 * f; e < 3 * f + 3; ++e) {
                    sum +=
                        length_[e] * (angle_[m_.twin_[e] / 3] - transport_[e] - kTurn * turns_[e]);
                    total += length_[e];
                }
                const double target = sum / total;
                residual            = std::max(residual, std::abs(target - angle_[f]));
                angle_[f]           = target;
            }
            if (residual < 1.e-10) {
                break;
            }
        }
        if (Charge(a) || Charge(b) || count() + 2 > initial) {
            for (size_t i = 0; i < faces.size(); ++i) {
                angle_[faces[i]] = saved[i];
            }
            return false;
        }
        return true;
    }
};
}

/**
 * @brief Reduces nearby opposite singularities while respecting frozen edges.
 */
void Atlas::CancelPairs() {
    Defects          state(*this);
    std::vector<int> charge(fans_.size());
    for (int round = 0; round < 4; ++round) {
        for (Index v = 0; v < charge.size(); ++v) {
            charge[v] = state.Charge(v);
        }
        if (!round) {
            defects_ = std::count_if(charge.begin(), charge.end(), [](int c) { return c != 0; });
        }
        bool changed = false;
        for (const auto& pair : state.Pairs(charge)) {
            if (charge[pair[0]] && charge[pair[1]] && state.Cancel(pair)) {
                charge[pair[0]] = charge[pair[1]] = 0;
                changed                           = true;
            }
        }
        if (!changed) {
            break;
        }
    }
    for (Index f = 0; f < mesh_.normals_.size(); ++f) {
        const auto u = state.axis_[f], v = glm::cross(mesh_.normals_[f], u);
        mesh_.directions_[f] = std::cos(state.angle_[f]) * u + std::sin(state.angle_[f]) * v;
    }
}
}
