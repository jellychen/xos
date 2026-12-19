/**
 * @file quad-radial.cc
 * @brief Constructs closed surface charts without polar fans or duplicated seams.
 */

#include "quad-resample.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <numbers>
#include <unordered_map>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {

/**
 * @brief Projects cube charts onto a smooth radial shell with consistent winding.
 * @param field Unreduced connectivity and constraints.
 * @param source Input surface used for final closest-point placement.
 * @param limit Maximum count of quadrilaterals.
 * @param domain Grid nodes referenced by the returned patches.
 * @return A conforming grid or an empty vector when sharp or nonradial.
 */
std::vector<Quad>
RadialGrid(const Field& field, const TriangleProjector& source, size_t limit, Field& domain) {
    const auto n = Index(std::sqrt(double(limit / 6)));
    if (n < 2 || !field.constraints_.empty() ||
        field.normals_.size() + 4 != 2 * field.points_.size()) {
        return {};
    }
    const auto box    = source.Extents();
    const Vec  radius = (box.high_ - box.low_) * .5, center = box.low_ + radius;
    if (!(radius.x > 0 && radius.y > 0 && radius.z > 0)) {
        return {};
    }
    for (const auto& p : field.points_) {
        const Vec unit = (p - center) / radius;
        if (const double r = glm::dot(unit, unit); r < .73 || r > 1.32) {
            return {};
        }
    }
    const bool outward = glm::dot(field.normals_[0], field.points_[field.corners_[0]] - center) > 0;
    for (size_t f = 0; f < field.normals_.size(); ++f) {
        const Vec    direction = (field.points_[field.corners_[3 * f]] - center) / radius;
        const Vec    normal    = field.normals_[f] * radius;
        const double alignment = glm::dot(glm::normalize(direction), glm::normalize(normal));
        if ((outward ? alignment : -alignment) < .72) {
            return {};
        }
    }

    /*
     * Integer keys identify the same node from either adjacent chart.
     * The tangent mapping compresses cells near cube corners less than
     * direct normalization of uniformly spaced Cartesian samples.
     */
    const uint64_t      stride = n + 1;
    std::vector<double> tangent(stride);
    for (Index i = 0; i <= n; ++i) {
        tangent[i] = std::tan((double(i) / n - .5) * std::numbers::pi * .5);
    }
    std::vector<Quad> cells;
    cells.reserve(6 * n * n);
    domain.points_.reserve(6 * n * n + 2);
    domain.spacing_.push_back(glm::length(radius) * 2);
    std::unordered_map<uint64_t, Index> ids;
    ids.reserve(6 * n * n + 2);
    for (int axis = 0; axis < 3; ++axis) {
        for (Index side : {0u, n}) {
            const auto node = [&](Index u, Index v) {
                std::array<Index, 3> coord;
                coord[axis]            = side;
                coord[(axis + 1) % 3]  = u;
                coord[(axis + 2) % 3]  = v;
                const auto [x, y, z]   = coord;
                const uint64_t key     = (x * stride + y) * stride + z;
                const auto [it, first] = ids.try_emplace(key, domain.points_.size());
                if (first) {
                    const Vec d = glm::normalize(Vec(tangent[x], tangent[y], tangent[z]));
                    domain.points_.push_back(source.Project(center + radius * d));
                }
                return it->second;
            };
            for (Index i = 0; i < n; ++i) {
                for (Index j = 0; j < n; ++j) {
                    Quad q{node(i, j), node(i + 1, j), node(i + 1, j + 1), node(i, j + 1)};
                    if ((side == n) != outward) {
                        std::swap(q[1], q[3]);
                    }
                    cells.push_back(q);
                }
            }
        }
    }
    return cells;
}

/**
 * @brief Unrolls regular closed tracks and samples their mean arc length in both directions.
 * @param field Original patch vertices and creases.
 * @param patches Oriented input cells.
 * @param source Acceleration structure for projection to the full-resolution input.
 * @param limit Hard face budget.
 * @param reduced Whether strongly reduced scans need extra angular samples.
 * @param domain Reduced positions indexed by the returned cells.
 * @return A fully periodic chart. Twisted seams and irregular vertices are rejected.
 */
std::vector<Quad> PeriodicGrid(
    const Field&             field,
    std::span<const Quad>    patches,
    const TriangleProjector& source,
    size_t                   limit,
    bool                     reduced,
    Field&                   domain) {
    if (limit < 16 || patches.size() <= limit || patches.size() != field.points_.size() ||
        patches.size() >= UINT32_MAX / 4 || !field.constraints_.empty()) {
        return {};
    }
    std::vector<Index>                  twin(4 * patches.size(), UINT32_MAX);
    std::unordered_map<uint64_t, Index> sides;
    sides.reserve(twin.size() / 2);
    const auto turn = [](Index e, Index k) { return (e & ~3u) + ((e + k) & 3u); };
    const auto tail = [&](Index e) { return patches[e / 4][e % 4]; };
    for (Index e = 0; e < twin.size(); ++e) {
        const auto a = tail(e), b = tail(turn(e, 1));
        const auto [it, first] = sides.emplace(Key(a, b), e);
        if (!first) {
            const auto t = it->second;
            if (tail(t) != b || twin[t] != UINT32_MAX) {
                return {};
            }
            twin[t] = e;
            twin[e] = t;
        }
    }
    if (std::find(twin.begin(), twin.end(), UINT32_MAX) != twin.end()) {
        return {};
    }

    /*
     * Walk each face once with a common local origin. Both translations
     * must commute, and a complete period must restore the starting edge.
     */
    const auto                 along  = [&](Index e) { return turn(twin[turn(e, 1)], 1); };
    const auto                 across = [&](Index e) { return twin[turn(e, 2)]; };
    std::vector<unsigned char> seen(patches.size());
    std::vector<Index>         order;
    order.reserve(patches.size());
    std::vector<Quad> cells;
    cells.reserve(limit);
    domain.points_.reserve(limit);
    for (Index seed = 0; seed < patches.size(); ++seed) {
        if (seen[seed]) {
            continue;
        }
        order.clear();
        Index width = 0, height = 0;
        Index row = 4 * seed;
        do {
            Index e     = row;
            Index count = 0;
            do {
                if (seen[e / 4] || along(across(e)) != across(along(e))) {
                    return {};
                }
                seen[e / 4] = 1;
                order.push_back(e);
                ++count;
                e = along(e);
            } while (e != row);
            if (height && count != width) {
                return {};
            }
            width = count;
            ++height;
            row = across(row);
        } while (row != 4 * seed);

        /*
         * Keep both periodic seams independent for every shell. Allocate
         * complete tracks in proportion to the input sampling of that shell.
         */
        const size_t budget = limit * order.size() / patches.size();
        if (budget < 16 || width < 4 || height < 4) {
            return {};
        }

        std::vector<double> u(width + 1), v(height + 1);
        for (Index i = 0; i < order.size(); ++i) {
            const auto  e = order[i];
            const auto& p = field.points_[tail(e)];
            u[1 + i % width] += glm::length(field.points_[tail(turn(e, 1))] - p) / height;
            v[1 + i / width] += glm::length(field.points_[tail(turn(e, 3))] - p) / width;
        }
        std::partial_sum(u.begin(), u.end(), u.begin());
        std::partial_sum(v.begin(), v.end(), v.begin());
        const double ideal = std::sqrt(budget * u.back() / v.back());
        /*
         * Cap the angular gap on narrow tubes. Sixteen intervals per
         * turn avoid pronounced shrinkage even on the innermost shell.
         */
        const auto  root      = Index(std::sqrt(double(budget)));
        const Index minimum   = std::clamp(root / 2, reduced ? std::min(10u, root) : 4u, 16u);
        const auto  lowCount  = std::min(width, minimum);
        const auto  highCount = std::min(width, Index(budget / std::min(height, minimum)));
        const Index columns =
            Index(std::clamp(std::round(ideal), double(lowCount), double(highCount)));
        const Index rows   = std::min(height, Index(budget / columns));
        const auto  locate = [](const std::vector<double>& distances, Index i, Index n) {
            const double target = distances.back() * double(i) / n;
            const auto   at     = std::upper_bound(distances.begin(), distances.end() - 1, target);
            const Index  k      = Index(at - distances.begin() - 1);
            return std::pair{k, (target - distances[k]) / (distances[k + 1] - distances[k])};
        };
        const Index offset = domain.points_.size();
        for (Index j = 0; j < rows; ++j) {
            const auto [y, fy] = locate(v, j, rows);
            for (Index i = 0; i < columns; ++i) {
                const auto [x, fx] = locate(u, i, columns);
                const auto edge    = order[y * width + x];
                const auto point   = [&](Index k) { return field.points_[tail(turn(edge, k))]; };
                const Vec  low     = glm::mix(point(0), point(1), fx);
                const Vec  high    = glm::mix(point(3), point(2), fx);
                domain.points_.push_back(source.Project(glm::mix(low, high, fy)));
                const Index a = columns * j, b = columns * ((j + 1) % rows),
                            next = (i + 1) % columns;
                cells.push_back(
                    {offset + a + i, offset + a + next, offset + b + next, offset + b + i});
            }
        }
        /*
         * A polygon inscribed in a circular arc loses area at second order.
         * Remove the normal component of the two centered second differences
         * with the 1/12 factor from integrating a linear chord's height error.
         * Keep all tangential coordinates fixed along the periodic tracks.
         */
        if (reduced) {
            const auto       grid = std::span<const Vec>(domain.points_).subspan(offset);
            std::vector<Vec> corrected(grid.size());
            for (Index j = 0; j < rows; ++j) {
                for (Index i = 0; i < columns; ++i) {
                    const auto  center = j * columns + i;
                    const auto& p      = grid[center];
                    const auto  a      = grid[j * columns + (i + columns - 1) % columns] - p;
                    const auto  b      = grid[j * columns + (i + 1) % columns] - p;
                    const auto  c      = grid[((j + rows - 1) % rows) * columns + i] - p;
                    const auto  d      = grid[((j + 1) % rows) * columns + i] - p;
                    const auto  axis   = glm::cross(b - a, d - c);
                    const auto  square = glm::dot(axis, axis);
                    if (!(square > 0)) {
                        return {};
                    }
                    corrected[center] = p - axis * (glm::dot(axis, a + b + c + d) / (12. * square));
                }
            }
            std::copy(corrected.begin(), corrected.end(), domain.points_.begin() + offset);
        }
    }
    domain.spacing_.push_back(glm::length(source.Extents().high_ - source.Extents().low_));
    return cells;
}

}
