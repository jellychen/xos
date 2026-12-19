/**
 * @file quad-singular.cc
 * @brief Cancels nearby opposite quarter turns on a closed tangent field.
 */

#include "quad-field.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {
namespace {
constexpr double kQuarter = std::numbers::pi / 2;

/**
 * @brief Measures discrete winding in edge-local frames, independent of the axis representative.
 * @param mesh Closed prepared triangle mesh with per-face normals.
 * @param axes Unit tangent directions on the faces.
 * @param charge Signed quarter turns around each vertex.
 * @param residual Difference left on each oriented edge after removing whole quarter turns.
 * @return Number of vertices whose transported axes fail to close.
 */
size_t Winding(
    const Field&         mesh,
    std::span<const Vec> axes,
    std::vector<int>&    charge,
    std::vector<double>& residual) {
    std::fill(charge.begin(), charge.end(), 0);
    for (Index e = 0; e < mesh.corners_.size(); ++e) {
        const auto t = mesh.twin_[e];
        if (t < e) {
            continue;
        }
        const auto a = mesh.corners_[e], b = mesh.corners_[t];
        const auto hinge = mesh.points_[b] - mesh.points_[a];
        const auto angle = [&](Index f) {
            return std::atan2(
                glm::dot(axes[f], glm::cross(mesh.normals_[f], hinge)), glm::dot(axes[f], hinge));
        };
        const double delta = angle(t / 3) - angle(e / 3);
        const int    jump  = int(std::round(delta / kQuarter));
        residual[e]        = delta - jump * kQuarter;
        residual[t]        = -residual[e];
        charge[a] += jump;
        charge[b] -= jump;
    }
    size_t count = 0;
    for (auto& c : charge) {
        c = (c % 4 + 5) % 4 - 1;
        count += c != 0;
    }
    return count;
}

/**
 * @brief Moves integer jumps along short, disjoint paths between opposite defects.
 * @param mesh Prepared triangle mesh.
 * @param first One outgoing edge at each vertex.
 * @param charge Quarter-turn defects from the current axes.
 * @param residual Oriented mismatch remaining after the proposed cancellations.
 * @return Number of candidate pairs.
 */
size_t PairWindings(
    const Field&           mesh,
    std::span<const Index> first,
    std::span<const int>   charge,
    std::vector<double>&   residual) {
    const auto                   n = first.size();
    std::vector<unsigned char>   reserved(n);
    std::vector<Index>           visited(n, UINT32_MAX), parent(n);
    constexpr size_t             kCapacity = 96;
    std::array<Index, kCapacity> queue;
    size_t                       pairs = 0;
    for (Index start = 0; start < n; ++start) {
        if (charge[start] != 1 || reserved[start] || first[start] == UINT32_MAX) {
            continue;
        }
        queue[0]       = start;
        visited[start] = start;
        size_t begin = 0, end = 1;
        Index  finish = UINT32_MAX;
        for (int depth = 0; depth < 3 && begin < end && finish == UINT32_MAX; ++depth) {
            const auto stop = end;
            for (; begin < stop && finish == UINT32_MAX; ++begin) {
                const auto v = queue[begin];
                auto       e = first[v];
                do {
                    const auto t = mesh.twin_[e], u = mesh.corners_[t];
                    if (visited[u] != start && !reserved[u]) {
                        visited[u] = start;
                        parent[u]  = e;
                        if (charge[u] == -1) {
                            finish = u;
                            break;
                        }
                        if (!charge[u] && end < queue.size()) {
                            queue[end++] = u;
                        }
                    }
                    e = Next(t);
                } while (e != first[v]);
            }
        }
        if (finish == UINT32_MAX) {
            continue;
        }
        ++pairs;
        reserved[start] = 1;
        for (auto v = finish; v != start;) {
            reserved[v]     = 1;
            const auto edge = parent[v];
            residual[edge] += kQuarter;
            residual[mesh.twin_[edge]] -= kQuarter;
            v = mesh.corners_[edge];
        }
    }
    return pairs;
}
}

/**
 * @brief Resolves angular offsets on the dual graph and retains only a net defect reduction.
 * @return Number of eliminated field defects, before extracting any quads.
 */
size_t Field::SimplifyDirections() {
    if (!constraints_.empty() || directions_.size() != normals_.size() ||
        twin_.size() != corners_.size()) {
        return 0;
    }
    std::vector<Index>  first(points_.size(), UINT32_MAX);
    std::vector<double> length(corners_.size()), residual(corners_.size());
    for (Index e = 0; e < corners_.size(); ++e) {
        const auto t = twin_[e];
        if (t == e) {
            return 0;
        }
        first[corners_[e]] = e;
        length[e]          = glm::length(points_[corners_[e]] - points_[corners_[t]]);
    }
    std::vector<int>    charge(points_.size());
    const auto          initial = Winding(*this, directions_, charge, residual);
    auto                current = initial;
    std::vector<double> correction(normals_.size());
    std::vector<Vec>    trial(normals_.size());
    for (int round = 0; round < 4 && current > 1; ++round) {
        if (!PairWindings(*this, first, charge, residual)) {
            break;
        }
        /*
         * Keep jumps fixed while minimizing the angular mismatch on each
         * hinge. The diagonal term removes the common rotation nullspace.
         */
        std::fill(correction.begin(), correction.end(), 0.);
        for (int sweep = 0; sweep < 32; ++sweep) {
            double change = 0;
            for (Index f = 0; f < normals_.size(); ++f) {
                double sum = 0, weight = 0;
                for (Index e = 3 * f; e < 3 * f + 3; ++e) {
                    sum += length[e] * (correction[twin_[e] / 3] + residual[e]);
                    weight += length[e];
                }
                const double angle = sum / (weight * 1.005);
                change             = std::max(change, std::abs(angle - correction[f]));
                correction[f]      = angle;
            }
            if (change < 1.e-7) {
                break;
            }
        }
        for (size_t f = 0; f < trial.size(); ++f) {
            const auto u = directions_[f];
            trial[f] =
                std::cos(correction[f]) * u + std::sin(correction[f]) * glm::cross(normals_[f], u);
        }
        const auto after = Winding(*this, trial, charge, residual);
        if (after >= current) {
            break;
        }
        current = after;
        directions_.swap(trial);
    }
    return initial - current;
}
}
