/**
 * @file diagnostics.cc
 * @brief Finds close unrelated controls in deterministic cell order.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "diagnostics.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <unordered_map>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using Cell = std::array<std::int64_t, 3>;

/**
 * @brief Maps a position to the signed cell grid with saturating integer conversion.
 * @param point Finite model coordinates.
 * @param length Width of one cell.
 * @return Integer cell coordinates.
 */
Cell CellAt(glm::dvec3 point, double length) noexcept {
    Cell result{};
    for (int i = 0; i < 3; ++i) {
        const double   f  = std::floor(point[i] / length);
        constexpr auto lo = std::numeric_limits<std::int64_t>::min();
        constexpr auto hi = std::numeric_limits<std::int64_t>::max();
        result[i]         = f <= static_cast<double>(lo)   ? lo
                            : f >= static_cast<double>(hi) ? hi
                                                           : static_cast<std::int64_t>(f);
    }
    return result;
}

/**
 * @brief Adds a neighboring offset without signed overflow.
 * @param x Cell coordinate.
 * @param delta Neighbor step from minus one to one.
 * @return Saturated cell coordinate.
 */
std::int64_t NextCell(std::int64_t x, int delta) noexcept {
    if ((delta > 0 && x == std::numeric_limits<std::int64_t>::max()) ||
        (delta < 0 && x == std::numeric_limits<std::int64_t>::min())) {
        return x;
    }
    return x + delta;
}

/**
 * @brief Computes the median positive step using a single selection.
 * @param net Record-order controls.
 * @param tolerance Minimum distinct step.
 * @return Median spacing or zero when no valid step exists.
 */
double Spacing(const ControlNet& net, double tolerance) {
    const auto [nu, nv] = net.count_;
    std::vector<double> steps;
    steps.reserve((nu - 1) * nv + nu * (nv - 1));
    const auto add = [&](std::size_t a, std::size_t b) {
        const double distance = glm::distance(net.points_[a], net.points_[b]);
        if (distance > tolerance && std::isfinite(distance)) {
            steps.push_back(distance);
        }
    };
    for (std::size_t i = 0; i < net.points_.size(); ++i) {
        if (i >= nv) {
            add(i - nv, i);
        }
        if (i % nv) {
            add(i - 1, i);
        }
    }
    if (steps.empty()) {
        return 0.;
    }
    auto middle = steps.begin() + static_cast<std::ptrdiff_t>(steps.size() / 2);
    std::nth_element(steps.begin(), middle, steps.end());
    return steps.size() % 2 ? *middle : .5 * (*middle + *std::max_element(steps.begin(), middle));
}

/**
 * @brief Searches the 27 adjacent cells and excludes known creases and tied controls.
 * @param check Findings and control positions.
 * @param coincident Minimum distinct distance.
 * @param runs Direction flags of neighboring lines.
 */
void Nearby(NetCheck& check, double coincident, std::span<const unsigned char> runs) {
    const auto&              net    = check.net_;
    const auto&              points = net.points_;
    const auto               size = points.size(), nv = net.count_[1];
    std::vector<std::size_t> group(size, size), next(size, size);
    for (std::size_t i = 0; i < net.ties_.size(); ++i) {
        for (const auto& p : net.ties_[i]) {
            group[p[0] * nv + p[1]] = i;
        }
    }
    const auto hash = [](const Cell& cell) noexcept {
        std::size_t value = 0;
        for (const auto x : cell) {
            value ^= std::hash<std::int64_t>{}(x) + 0x9e3779b9u + (value << 6) + (value >> 2);
        }
        return value;
    };
    std::unordered_map<Cell, std::size_t, decltype(hash)> heads(0, hash);
    heads.reserve(size);
    for (auto i = size; i-- > 0;) {
        auto [it, inserted] = heads.try_emplace(CellAt(points[i], check.near_limit_), i);
        if (!inserted) {
            next[i]    = it->second;
            it->second = i;
        }
    }
    const auto index = [nv](std::size_t i) { return NetIndex{i / nv, i % nv}; };
    const auto visit = [&](std::size_t i, const Cell& key) {
        const auto it = heads.find(key);
        if (it == heads.end()) {
            return;
        }
        for (auto j = it->second; j < size; j = next[j]) {
            if (j <= i || (group[i] != size && group[i] == group[j])) {
                continue;
            }
            if ((j - i == nv && (runs[i] & 1)) || (j - i == 1 && (runs[i] & 2))) {
                continue;
            }
            const double distance = glm::distance(points[i], points[j]);
            if (!(distance > coincident && distance <= check.near_limit_)) {
                continue;
            }
            if (check.near_.size() == 1000) {
                check.near_truncated_ = true;
                return;
            }
            NearPair pair{index(i), index(j), distance, .5 * (points[i] + points[j]), {}};
            if (!net.rational_) {
                pair.join_bound_ = .5 * distance;
            }
            check.near_.push_back(pair);
        }
    };
    for (std::size_t i = 0; i < size && !check.near_truncated_; ++i) {
        const auto [x, y, z] = CellAt(points[i], check.near_limit_);
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dz = -1; dz <= 1; ++dz) {
                    visit(i, {NextCell(x, dx), NextCell(y, dy), NextCell(z, dz)});
                }
            }
        }
    }
    std::ranges::sort(check.near_, [](const NearPair& a, const NearPair& b) {
        return a.a_ == b.a_ ? a.b_ < b.b_ : a.a_ < b.a_;
    });
}
}

/**
 * @brief Evaluates the spacing and crease thresholds in the original grid order.
 * @param surface Original support.
 * @param coincident Coincidence distance.
 * @param tolerance Requested reduction tolerance.
 * @param check Output with an already read net.
 */
void InspectNet(const Surface& surface, double coincident, double tolerance, NetCheck& check) {
    auto& net    = check.net_;
    check.knots_ = InspectKnots(surface, net, tolerance);
    std::vector<glm::dvec3> original;
    if (net.rational_) {
        original.resize(net.points_.size());
        const auto [nu, nv]  = net.count_;
        const auto& controls = surface.ControlNet()->controls_;
        for (std::size_t i = 0; i < original.size(); ++i) {
            const auto& p = controls[i / nv + nu * (i % nv)];
            original[i]   = glm::dvec3(p) * (1. / p.w);
        }
        original.swap(net.points_);
    }
    check.spacing_      = Spacing(net, coincident);
    check.near_limit_   = .05 * check.spacing_;
    check.crease_limit_ = .25 * check.spacing_;
    if (check.spacing_ > 0. && std::isfinite(check.spacing_)) {
        std::vector<unsigned char> runs(net.points_.size());
        InspectCreases(check, coincident, runs);
        if (check.near_limit_ > coincident) {
            Nearby(check, coincident, runs);
        }
    }
    if (net.rational_) {
        original.swap(net.points_);
    }
}
}

}
