/**
 * @file rasterize.cc
 * @brief Samples triangle distances and signs them by oriented column crossings.
 */

#include "distance-grid.h"
#include "base/math/nearest.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>

#include <glm/common.hpp>

namespace XOS::TS::Detail {
namespace {
using Vec = glm::dvec3;

/**
 * @brief Uses half-open projected edges so adjacent triangles count each shared hit once.
 * @param a First operand.
 * @param b Second operand.
 * @param x X component.
 * @param y Y component.
 * @return True if the requested operation succeeds.
 */
bool Covers(Vec a, Vec b, double x, double y) {
    const auto   edge = b - a;
    const double turn = edge.x * (y - a.y) - edge.y * (x - a.x);
    return turn > 0 || (turn == 0 && (edge.y > 0 || (edge.y == 0 && edge.x < 0)));
}
}

/**
 * @brief Performs the rasterize step for level sets.
 * @param triangles Triangles in input order.
 * @param solid Fill sealed cavities using exterior connectivity.
 * @throws std::out_of_range Voxel coordinates exceed signed grid storage.
 */
void DistanceGrid::Rasterize(const std::vector<Triangle3>& triangles, bool solid) {
    using Event = std::pair<double, int>;
    std::unordered_map<Key, std::vector<Event>> crossings;
    const double                                radius = std::max(2.0, double(limit_) / spacing_);
    for (const auto& triangle : triangles) {
        const auto& [a, b, c] = triangle;
        const auto   normal   = glm::cross(b - a, c - a);
        const double length   = glm::length(normal);
        if (length == 0) {
            continue;
        }
        const Vec low  = glm::min(a, glm::min(b, c)) - radius,
                  high = glm::max(a, glm::max(b, c)) + radius;
        for (int axis = 0; axis < 3; ++axis) {
            if (!(low[axis] > std::numeric_limits<int>::min() + 8.0 &&
                  high[axis] < std::numeric_limits<int>::max() - 8.0)) {
                throw std::out_of_range("Voxel coordinates exceed signed grid storage");
            }
        }
        const auto start = Lattice(glm::ceil(low)), end = Lattice(glm::floor(high));
        for (int x = start.x; x <= end.x; ++x) {
            for (int y = start.y; y <= end.y; ++y) {
                const auto key    = Column(x, y);
                int        bottom = start.z, top = end.z;
                if (normal.z != 0) {
                    const double z = a.z - ((x - a.x) * normal.x + (y - a.y) * normal.y) / normal.z;
                    const auto&  u = normal.z > 0 ? b : c;
                    const auto&  v = normal.z > 0 ? c : b;
                    if (!solid && Covers(a, u, x, y) && Covers(u, v, x, y) && Covers(v, a, x, y)) {
                        crossings[key].emplace_back(z, normal.z > 0 ? -1 : 1);
                    }
                    const double extent = radius * length / std::abs(normal.z);
                    if (z - extent > top || z + extent < bottom) {
                        continue;
                    }
                    bottom = int(std::max(double(bottom), std::ceil(z - extent)));
                    top    = int(std::min(double(top), std::floor(z + extent)));
                }
                Line* line = nullptr;
                for (int z = bottom; z <= top; ++z) {
                    const Vec    p(x, y, z);
                    const auto   q        = Math::Nearest::OnTriangle(p, a, b, c);
                    const double distance = Math::Nearest::Squared(q - p);
                    if (distance > radius * radius) {
                        continue;
                    }
                    if (!line) {
                        line = &lines_[key];
                    }
                    Insert(*line, z, static_cast<float>(std::sqrt(distance)) * spacing_);
                }
            }
        }
    }

    if (solid && !FillExterior(triangles)) {
        Clear();
        return;
    }
    if (!solid) {
        for (auto& [key, line] : lines_) {
            auto events = crossings.find(key);
            if (events == crossings.end()) {
                continue;
            }
            auto& hits = events->second;
            std::sort(hits.begin(), hits.end());
            auto next    = hits.begin();
            int  winding = 0;
            for (auto& [z, value] : line) {
                while (next != hits.end() && next->first <= z) {
                    winding += next++->second;
                }
                if (winding != 0) {
                    value = -value;
                }
            }
        }
    }
    /*
     * Seed a 26-neighborhood around cells touched by the surface. Additional
     * band layers grow through face neighbors, preserving the discrete stencil
     * at edges and corners of the band.
     */
    Columns              band;
    const float          threshold = std::sqrt(0.75f) * spacing_;
    std::vector<Lattice> fringe;
    /*
     * All samples in a column arrive in ascending depth order. Resolve
     * neighboring columns once and advance one cursor per neighbor. Keep
     * the first-insertion order for reproducible surface-net vertex indices.
     */
    for (const auto& [key, line] : lines_) {
        const auto seed = std::find_if(line.begin(), line.end(), [&](auto sample) {
            return std::abs(sample.second) <= threshold;
        });
        if (seed == line.end()) {
            continue;
        }
        std::array<Key, 9>         keys;
        std::array<const Line*, 9> neighbors;
        std::array<Line*, 9>       output{};
        std::array<size_t, 9>      cursor{};
        size_t                     count  = 0;
        const auto                 origin = Position(key, 0);
        for (int x = origin.x - 1; x <= origin.x + 1; ++x) {
            for (int y = origin.y - 1; y <= origin.y + 1; ++y) {
                const auto found = lines_.find(Column(x, y));
                if (found != lines_.end()) {
                    keys[count]        = found->first;
                    neighbors[count++] = &found->second;
                }
            }
        }
        for (auto it = seed; it != line.end(); ++it) {
            if (std::abs(it->second) > threshold) {
                continue;
            }
            const int z = it->first;
            for (size_t i = 0; i < count; ++i) {
                const auto& adjacent = *neighbors[i];
                auto&       next     = cursor[i];
                while (next < adjacent.size() && adjacent[next].first < z - 1) {
                    ++next;
                }
                while (next < adjacent.size() && adjacent[next].first <= z + 1) {
                    if (!output[i]) {
                        output[i] = &band[keys[i]];
                    }
                    const auto [depth, value] = adjacent[next++];
                    Insert(*output[i], depth, value);
                }
            }
        }
    }
    if (limit_ > 2 * spacing_) {
        for (const auto& [key, line] : band) {
            for (auto [z, value] : line) {
                fringe.push_back(Position(key, z));
            }
        }

        for (size_t index = 0; index < fringe.size(); ++index) {
            const auto p = fringe[index];
            for (int axis = 0; axis < 3; ++axis) {
                for (int sign : {-1, 1}) {
                    auto q = p;
                    q[axis] += sign;
                    float value = At(q);
                    if (std::abs(value) >= limit_) {
                        continue;
                    }
                    auto&      line  = band[Column(q.x, q.y)];
                    const auto count = line.size();
                    Insert(line, q.z, value);
                    if (line.size() != count && std::abs(value) + spacing_ < limit_) {
                        fringe.push_back(q);
                    }
                }
            }
        }
    }
    lines_ = std::move(band);
    UpdateInterior();
    Normalize(true);
    Trim();
}
}
