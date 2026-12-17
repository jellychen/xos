/**
 * @file shell-topology.cc
 * @brief Recovers topological vertices from oriented halfedge cycles after welding.
 */

#include "shell-topology.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail {
namespace {

using Index = uint32_t;
using Vec   = glm::dvec3;

/**
 * @brief End.
 */
constexpr Index kEnd = std::numeric_limits<Index>::max();

/**
 * @brief Computes a ray into a face perpendicular to an incident edge.
 * @param mesh Boundary whose loops are consistently oriented.
 * @param corner Starting corner of the halfedge.
 * @param edge Vector along the directed halfedge.
 * @return Vector pointing into the face.
 */
Vec FaceRay(const Boundary& mesh, Index corner, const Vec& edge) {
    const auto last   = std::upper_bound(mesh.offsets_.begin(), mesh.offsets_.end(), corner);
    const auto loop   = mesh.Loop(last - mesh.offsets_.begin() - 1);
    const auto origin = mesh.points_[loop.front()];
    Vec        normal(0);
    for (size_t i = 2; i < loop.size(); ++i) {
        normal += glm::cross(mesh.points_[loop[i - 1]] - origin, mesh.points_[loop[i]] - origin);
    }

    return glm::cross(normal, edge);
}

/**
 * @brief Pairs the sectors.
 * @param mesh Read-only surface mesh.
 * @param next Next.
 * @param incident Incident.
 * @param around Around.
 * @throws std::domain_error Inconsistent solid edge orientation.
 */
void PairSectors(
    const Boundary&        mesh,
    std::span<const Index> next,
    std::span<const Index> incident,
    std::span<Index>       around) {
    auto pair = [&](Index a, Index b) {
        if (mesh.corners_[a] != mesh.corners_[next[b]]) {
            throw std::domain_error("Inconsistent solid edge orientation");
        }
        around[a] = next[b];
        around[b] = next[a];
    };
    if (incident.size() == 2) {
        pair(incident[0], incident[1]);
        return;
    }
    if (incident.size() % 2 != 0) {
        throw std::domain_error("Open boolean boundary");
    }

    /*
     * Along low to high, a forward face bounds material clockwise from its ray.
     * The immediately preceding reverse face closes that sector. A contact or XOR
     * can have several distinct sectors even though all endpoints coincide.
     */
    const auto start       = incident.front();
    const auto [low, high] = std::minmax(mesh.corners_[start], mesh.corners_[next[start]]);
    const Vec axis         = glm::normalize(mesh.points_[high] - mesh.points_[low]);
    const Vec ref          = std::abs(axis.x) < 0.75 ? Vec(1, 0, 0) : Vec(0, 1, 0);
    const Vec u = glm::normalize(glm::cross(axis, ref)), v = glm::cross(axis, u);
    std::vector<std::pair<double, Index>> order;
    order.reserve(incident.size());
    for (auto side : incident) {
        const auto ray = FaceRay(mesh, side, mesh.corners_[side] == low ? axis : -axis);
        order.emplace_back(std::atan2(glm::dot(v, ray), glm::dot(u, ray)), side);
    }
    std::sort(order.begin(), order.end());
    auto previous = order.back().second;
    for (auto [angle, side] : order) {
        if (mesh.corners_[side] == low) {
            pair(side, previous);
        }
        previous = side;
    }
}
}

/**
 * @brief Pairs opposite halfedges and separates disjoint vertex fans.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @throws std::domain_error Incomplete boolean contour.
 * @throws std::length_error Too many solid vertices.
 */
void CloseShell(Boundary& mesh) {
    auto& corners = mesh.corners_;
    if (corners.empty()) {
        mesh.points_.clear();
        return;
    }
    std::vector<Index> next(corners.size()), around(corners.size(), kEnd);
    std::vector<Index> shared;
    std::vector<Index> lastFace(mesh.points_.size(), kEnd);
    {
        /*
         * Bucket by the lower endpoint. Walking a bucket only visits edges meeting
         * that vertex. No hash nodes or per-face allocations are needed.
         */
        std::vector<Index> heads(mesh.points_.size(), kEnd), link(corners.size());
        for (size_t f = 0; f < mesh.Count(); ++f) {
            const auto first = mesh.offsets_[f], last = mesh.offsets_[f + 1];
            if (last - first < 3) {
                throw std::domain_error("Incomplete boolean contour");
            }
            const Vec origin = glm::vec3(mesh.points_[corners[first]]);
            Vec       normal(0);
            for (Index i = first; i < last; ++i) {
                next[i]         = (i + 1 == last) ? first : i + 1;
                const auto from = corners[i], to = corners[next[i]];
                const int  low = std::min(from, to);
                if (std::exchange(lastFace[from], static_cast<Index>(f)) == f) {
                    throw std::domain_error("Unresolved support edge");
                }

                /*
                 * The public mesh adapter stores floats. A valid double-precision
                 * intersection may collapse when coordinates are exported.
                 */
                const Vec a = glm::vec3(mesh.points_[from]), b = glm::vec3(mesh.points_[to]);
                normal += glm::cross(a - origin, b - origin);
                if (a == b) {
                    throw std::domain_error("Collapsed boolean edge");
                }
                link[i] = std::exchange(heads[low], i);
            }
            const double area = glm::dot(normal, normal);
            if (!(area > 0) || !std::isfinite(area)) {
                throw std::domain_error("Degenerate boolean face");
            }
        }
        std::vector<Index> incident;
        incident.reserve(4);
        auto high = [&](Index i) { return std::max(corners[i], corners[next[i]]); };
        for (auto head : heads) {
            while (head != kEnd) {
                incident.clear();
                const int upper = high(head);
                auto*     slot  = &head;
                while (*slot != kEnd) {
                    const auto i = *slot;
                    if (high(i) == upper) {
                        incident.push_back(i);
                        *slot = link[i];
                    } else {
                        slot = &link[i];
                    }
                }
                PairSectors(mesh, next, incident, around);
                if (incident.size() > 2) {
                    shared.insert(shared.end(), incident.begin(), incident.end());
                }
            }
        }
    }

    /*
     * Each successor cycle is one connected fan. Reuse the first point and
     * duplicate coordinates only where another independent fan meets it.
     */
    std::vector<unsigned char> used(mesh.points_.size());
    for (Index start = 0; start < corners.size(); ++start) {
        if (around[start] == kEnd) {
            continue;
        }
        const int original = corners[start];
        int       id       = original;
        if (used[original]) {
            if (mesh.points_.size() >= std::numeric_limits<int>::max()) {
                throw std::length_error("Too many solid vertices");
            }
            id = static_cast<int>(mesh.points_.size());
            mesh.points_.push_back(mesh.points_[original]);
        }
        used[original] = 1;
        auto current   = start;
        do {
            if (current == kEnd || corners[current] != original) {
                throw std::domain_error("Broken vertex fan");
            }
            corners[current] = id;
            current          = std::exchange(around[current], kEnd);
        } while (current != start);
    }
    if (!shared.empty()) {
        /*
         * Distinct geometric sectors must have distinct directed edges even if
         * the corresponding shells are connected elsewhere.
         */
        auto key = [&](Index i) { return std::pair{corners[i], corners[next[i]]}; };
        std::sort(shared.begin(), shared.end(), [&](Index i, Index j) { return key(i) < key(j); });
        for (size_t i = 1; i < shared.size(); ++i) {
            if (key(shared[i - 1]) == key(shared[i])) {
                throw std::domain_error("Multiple faces on the same directed edge");
            }
        }
    }
    if (std::find(used.begin(), used.end(), 0) != used.end()) {
        std::vector<int> remap(mesh.points_.size());
        size_t           count = 0;
        for (size_t i = 0; i < remap.size(); ++i) {
            if (i >= used.size() || used[i]) {
                remap[i]              = static_cast<int>(count);
                mesh.points_[count++] = mesh.points_[i];
            }
        }
        mesh.points_.resize(count);
        for (int& id : corners) {
            id = remap[id];
        }
    }
}
}
