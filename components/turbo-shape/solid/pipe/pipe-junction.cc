/**
 * @file pipe-junction.cc
 * @brief Stitches ordered branch controls to a shared radial junction cage.
 * @details Adapted from SolidCore form_pipe and cad-geom. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "pipe-geometry.h"

#include "pipe-limits.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

using Point = glm::dvec3;
using Axes  = std::array<unsigned, 6>;

/**
 * @brief Axis order used to break equal port assignment scores.
 */
constexpr std::array<Point, 6> kAxes{
    Point(1., 0., 0.),
    Point(-1., 0., 0.),
    Point(0., 1., 0.),
    Point(0., -1., 0.),
    Point(0., 0., 1.),
    Point(0., 0., -1.)};

/**
 * @brief Reserves a distinct cube side for every port using the maximum total directional score.
 * @param ports Validated branch inputs.
 * @return Selected axis indices with unused slots marked by six.
 */
Axes Assign(std::span<const JunctionPort> ports) {
    Axes       choice{6, 6, 6, 6, 6, 6}, result = choice;
    double     best   = -std::numeric_limits<double>::infinity();
    const auto search = [&](auto& self, std::size_t i, unsigned used, double score) -> void {
        if (i == ports.size()) {
            if (score > best) {
                best   = score;
                result = choice;
            }
            return;
        }
        for (unsigned j = 0; j < 6; ++j) {
            if (!(used & (1u << j))) {
                choice[i] = j;
                self(
                    self, i + 1, used | (1u << j), score + glm::dot(ports[i].direction_, kAxes[j]));
            }
        }
    };
    search(search, 0, 0, 0.);
    return result;
}

/**
 * @brief Maps oriented grid coordinates to a shared integer cube lattice.
 * @param axis Chosen side.
 * @param n Number of intervals per side.
 * @param i Horizontal sample.
 * @param j Vertical sample.
 * @return Three-dimensional lattice key.
 */
glm::ivec3 Key(unsigned axis, int n, int i, int j) noexcept {
    switch (axis) {
    case 0:  return {n, i, j};
    case 1:  return {0, j, i};
    case 2:  return {i, n, n - j};
    case 3:  return {i, 0, j};
    case 4:  return {i, j, n};
    default: return {j, i, 0};
    }
}

/**
 * @brief Finds the cyclic offset minimizing squared displacement while preserving the requested
 * winding.
 * @param port Existing branch vertices.
 * @param points Source control positions.
 * @param wire Ordered indices of the generated collar.
 * @param controls Generated controls.
 * @param mapping Control remap indexed by temporary vertex.
 * @return False if no finite rotation is available.
 */
bool Match(
    const JunctionPort&          port,
    PipeGeometry::Path           points,
    std::span<const std::size_t> wire,
    PipeGeometry::Path           controls,
    std::span<std::size_t>       mapping) {
    const auto count = wire.size();
    const auto id    = [&](std::size_t shift, std::size_t i) {
        return port.ring_[(shift + (port.reverse_ ? count - i : i)) % count];
    };
    std::size_t offset = 0;
    double      best   = std::numeric_limits<double>::infinity();
    for (std::size_t j = 0; j < count; ++j) {
        double score = 0.;
        for (std::size_t i = 0; i < count; ++i) {
            const auto delta = controls[wire[i]] - points[id(j, i)];
            score += glm::dot(delta, delta);
        }
        if (score < best) {
            best   = score;
            offset = j;
        }
    }
    if (!std::isfinite(best)) {
        return false;
    }
    for (std::size_t i = 0; i < count; ++i) {
        mapping[wire[i]] = id(offset, i);
    }
    return true;
}
}

/**
 * @brief Connects three to six existing rims with a shared quadrilateral junction.
 * @param points Existing cage controls.
 * @param faces Existing face count for the editing budget.
 * @param center Junction center.
 * @param ports Branch directions, radii and oriented control rings.
 * @param density Number of intervals per octant, one through twelve.
 * @return Only new controls and faces indexed in the combined cage, or no value on refusal.
 */
std::optional<CagePiece> PipeGeometry::Junction(
    std::span<const glm::dvec3>   points,
    std::size_t                   faces,
    glm::dvec3                    center,
    std::span<const JunctionPort> ports,
    std::size_t                   density) {
    if (ports.size() < 3 || ports.size() > 6 || density < 1 || density > 12 ||
        !Detail::Finite(center) || points.size() > Detail::kPipeControls ||
        faces > Detail::kPipeFaces) {
        return {};
    }
    const auto added = (96 - 4 * ports.size()) * density * density;
    if (faces + added > Detail::kPipeFaces) {
        return {};
    }
    double            radius = 0.;
    std::vector<bool> used(points.size());
    for (const auto& port : ports) {
        if (!Detail::Finite(port.direction_) || port.ring_.size() != 8 * density ||
            !(port.radius_ >= .05 && port.radius_ <= 5000.)) {
            return {};
        }
        radius = std::max(radius, port.radius_);
        for (auto index : port.ring_) {
            if (index >= points.size() || used[index] || !Detail::Finite(points[index])) {
                return {};
            }
            used[index] = true;
        }
    }
    radius *= 1.35;
    const auto axes = Assign(ports);
    if (axes[0] >= 6) {
        return {};
    }
    const int                  low = int(density), high = 3 * low, n = 4 * low;
    constexpr auto             kNone = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> lattice((n + 1) * (n + 1) * (n + 1), kNone);
    const auto                 cell = [&](glm::ivec3 p) -> std::uint32_t& {
        return lattice[(p.z * (n + 1) + p.y) * (n + 1) + p.x];
    };
    CagePiece cage;
    cage.points_.reserve(added + ports.size() * 4 * density);
    cage.faces_.reserve(added);
    const auto node = [&](unsigned side, int i, int j) {
        const auto p  = Key(side, n, i, j);
        auto&      id = cell(p);
        if (id == kNone) {
            const auto dir = Point(p) * (2. / double(n)) - Point(1.);
            id             = static_cast<std::uint32_t>(cage.points_.size());
            cage.points_.push_back(center + (dir / glm::length(dir)) * radius);
        }
        return std::size_t(id);
    };
    for (unsigned side = 0; side < 6; ++side) {
        const bool hole = std::ranges::find(axes, side) != axes.end();
        for (int j = 0; j < n; ++j) {
            for (int i = 0; i < n; ++i) {
                if (hole && i >= low && i < high && j >= low && j < high) {
                    continue;
                }
                cage.faces_.push_back(
                    {node(side, i, j),
                     node(side, i + 1, j),
                     node(side, i + 1, j + 1),
                     node(side, i, j + 1)});
            }
        }
    }

    const auto count = cage.points_.size() - 8 * density * ports.size();
    if (count > Detail::kPipeControls - points.size()) {
        return {};
    }
    std::vector<std::size_t>    mapping(cage.points_.size(), kNone);
    std::array<std::size_t, 96> wire;
    for (std::size_t i = 0; i < ports.size(); ++i) {
        std::size_t cursor = 0;
        const auto  take   = [&](int x, int y) { wire[cursor++] = cell(Key(axes[i], n, x, y)); };
        for (int x = low; x < high; ++x) {
            take(x, low);
        }
        for (int y = low; y < high; ++y) {
            take(high, y);
        }
        for (int x = high; x > low; --x) {
            take(x, high);
        }
        for (int y = high; y > low; --y) {
            take(low, y);
        }
        if (!Match(ports[i], points, std::span(wire).first(cursor), cage.points_, mapping)) {
            return {};
        }
    }
    std::size_t next = 0;
    for (std::size_t i = 0; i < mapping.size(); ++i) {
        if (mapping[i] == kNone) {
            mapping[i]           = points.size() + next;
            cage.points_[next++] = cage.points_[i];
        }
    }
    cage.points_.resize(next);
    for (auto& face : cage.faces_) {
        for (auto& index : face) {
            index = mapping[index];
        }
    }
    return cage;
}
}
