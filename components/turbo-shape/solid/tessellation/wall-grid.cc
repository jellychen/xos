/**
 * @file wall-grid.cc
 * @brief Samples trimmed cones and cylinders in height rows with shared physical boundaries.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "wall-grid.h"

#include "solid/topo/wall-trim.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

namespace {
using Point             = glm::dvec3;
constexpr double kNoise = 32. * std::numeric_limits<double>::epsilon();

/**
 * @brief Finds the periodic support of a directed use.
 * @param shell Complete spatial edge and face tables.
 * @param use Index of a nonplanar use.
 * @return Borrowed support, null on tensor sides.
 */
const AxialForm* Wall(const Boundary& shell, unsigned use) noexcept {
    const auto face = shell.loops_[shell.uses_[use].loop_].face_;
    return std::get_if<AxialForm>(shell.geometry_->surfaces_[face].Form());
}

/**
 * @brief Finds the left and right longitudes at a requested height.
 * @param shell Candidate with verified side monotonicity.
 * @param wall Analytic support.
 * @param rails Left and right directed uses.
 * @param z Height relative to the lower rim.
 * @param result Increasing arc limits in radians.
 * @return True when both coordinates can be inverted.
 */
bool Limits(
    const Boundary&                shell,
    const AxialForm&               wall,
    const std::array<unsigned, 2>& rails,
    double                         z,
    glm::dvec2&                    result) noexcept {
    for (unsigned i = 0; i < 2; ++i) {
        const auto  use   = rails[i];
        const auto& curve = *shell.geometry_->curves_[shell.uses_[use].edge_];
        const auto  t     = EdgeParameter(shell, use, z);
        const auto  p     = t ? curve.Point(*t) : std::nullopt;
        if (!p) {
            return false;
        }
        result[i] = WallUV(wall, *p, 2 + i).x;
    }
    return result.x < result.y;
}

/**
 * @brief Sorts adjacent sampling stations and removes only numerical duplicates.
 * @param line Stations with fixed lower and upper endpoints.
 * @param end Upper limit of this axis.
 */
void Order(std::vector<double>& line, double end) {
    std::sort(line.begin(), line.end());
    std::size_t count = 1;
    for (const auto x : line) {
        if (x - line[count - 1] > kNoise * end && end - x > kNoise * end) {
            line[count++] = x;
        }
    }
    line.resize(count + 1);
    line.back() = end;
}
}

/**
 * @brief Inverts one monotone projected edge with a safeguarded Newton iteration.
 * @param shell Validated boundary.
 * @param use Directed edge.
 * @param station Normalized arc fraction, physical height or tensor coordinate.
 * @return Increasing spatial parameter, including exact knot hits.
 */
std::optional<double> EdgeParameter(const Boundary& shell, unsigned use, double station) noexcept {
    const auto& g    = *shell.geometry_;
    const auto& map  = g.maps_[use];
    const auto* wall = Wall(shell, use);
    if (!wall) {
        return map.Inverse(station);
    }
    const auto  side  = g.sides_[use];
    const auto& curve = *g.curves_[shell.uses_[use].edge_];
    const auto  a = map.nodes_.front(), b = map.nodes_.back();
    const auto  sign = b.y > a.y ? 1. : -1.;
    const auto  target =
        side < 2 ? std::lerp(std::min(a.y, b.y), std::max(a.y, b.y), station) : station;
    const auto it = std::lower_bound(
        map.nodes_.begin(), map.nodes_.end(), target, [sign](glm::dvec2 p, double y) {
            return sign * (p.y - y) < 0.;
        });
    if (it == map.nodes_.end()) {
        return {};
    }
    if (it->y == target) {
        return it->x;
    }
    if (it == map.nodes_.begin()) {
        return {};
    }
    double lo = it[-1].x, hi = it->x;
    double t = std::lerp(lo, hi, (target - it[-1].y) / (it->y - it[-1].y));
    for (unsigned step = 0; step < 52; ++step) {
        const auto jet = curve.Jet(t, 1);
        if (!jet) {
            return {};
        }
        const auto p = (*jet)[0], tangent = (*jet)[1];
        const auto uv    = WallUV(*wall, p, side);
        const auto delta = (side < 2 ? uv.x : uv.y) - target;
        if (std::abs(delta) <= .125 * kNoise * std::abs(b.y - a.y)) {
            return t;
        }
        const auto azimuth = glm::cross(wall->z_, p - wall->origin_);
        const auto speed   = side < 2 ? glm::dot(azimuth, tangent) / glm::dot(azimuth, azimuth)
                                      : glm::dot(wall->z_, tangent);
        (delta * sign < 0. ? lo : hi) = t;
        const auto next               = speed != 0. ? t - delta / speed : lo;
        t                             = next > lo && next < hi ? next : std::midpoint(lo, hi);
        if (t == lo || t == hi) {
            return std::abs(delta) <= kNoise * std::abs(b.y - a.y) ? std::optional(t)
                                                                   : std::nullopt;
        }
    }
    return {};
}

/**
 * @brief Evaluates the exact forward parameterization when transferring stations.
 * @param shell Complete spatial trim tables.
 * @param use Directed use receiving a station.
 * @param t Shared edge parameter.
 * @return Corresponding grid coordinate or no result.
 */
std::optional<double> EdgeStation(const Boundary& shell, unsigned use, double t) noexcept {
    const auto& g    = *shell.geometry_;
    const auto& map  = g.maps_[use];
    const auto* wall = Wall(shell, use);
    if (!wall) {
        return map.Value(t);
    }
    const auto p = g.curves_[shell.uses_[use].edge_]->Point(t);
    if (!p) {
        return {};
    }
    const auto side = g.sides_[use];
    const auto uv   = WallUV(*wall, *p, side);
    const auto a = map.nodes_.front().y, b = map.nodes_.back().y;
    return side < 2 ? (uv.x - std::min(a, b)) / std::abs(b - a) : uv.y;
}

/**
 * @brief Bounds radial sag on every triangle and checks rail chord error between rows.
 * @param shell Validated candidate.
 * @param face Linear axial support.
 * @param grid Reusable connectivity descriptor.
 * @param options Error, float origin and triangle budget.
 * @param tile Normalized angular stations, physical heights and sampled streams.
 * @return Success after all rows and float positions fit the error allowance.
 */
MeshStatus SampleWall(
    const Boundary&            shell,
    unsigned                   face,
    Grid&                      grid,
    const TessellationOptions& options,
    PatchTile&                 tile) {
    const auto& g      = *shell.geometry_;
    const auto& wall   = std::get<AxialForm>(*g.surfaces_[face].Form());
    const auto& loop   = shell.loops_[shell.faces_[face].first_];
    const auto  radius = std::max(wall.radius_, wall.end_radius_);
    const auto  angle  = std::min(1., std::sqrt(7.2 * options.tolerance_ / radius));
    const auto  slope  = (wall.end_radius_ - wall.radius_) / wall.height_;
    const auto  y      = glm::cross(wall.z_, wall.x_);
    const auto  radial = [&](double u) { return std::cos(u) * wall.x_ + std::sin(u) * y; };
    auto&       u      = tile.lines_[0];
    auto&       v      = tile.lines_[1];
    std::array<unsigned, 2> rails{};
    for (unsigned id = loop.first_; id < loop.first_ + loop.size_; ++id) {
        if (g.sides_[id] >= 2) {
            rails[g.sides_[id] - 2] = id;
        }
    }
    if (v.empty()) {
        for (const auto id : rails) {
            for (const auto node : g.maps_[id].nodes_) {
                v.push_back(node.y);
            }
        }
        Order(v, wall.height_);
    }

    /*
     * Split where either rail changes direction rapidly. The limits at
     * both ends of each row also bound the angles of its two diagonals.
     */
    std::vector<glm::dvec2> rows;
    double                  maximum = 0., drift = 0., error = 0.;
    const auto              r = [&](double z) { return wall.radius_ + slope * z; };
    for (unsigned pass = 0;; ++pass) {
        if (pass >= 32 || v.size() > 65536 || v.size() > options.max_triangles_) {
            return MeshStatus::BUDGET;
        }
        rows.resize(v.size());
        maximum = drift = error = 0.;
        std::vector<double> extra;
        for (std::size_t j = 0; j < v.size(); ++j) {
            if (!Limits(shell, wall, rails, v[j], rows[j])) {
                return MeshStatus::PRECISION;
            }
            maximum = std::max(maximum, rows[j].y - rows[j].x);
            if (!j) {
                continue;
            }
            const auto a = rows[j - 1], b = rows[j];
            const auto span = std::max(std::abs(a.x - b.x), std::abs(a.y - b.y));
            const auto lo = v[j - 1], hi = v[j];
            double     deviation = 0.;
            for (const double t : {.25, .5, .75}) {
                const auto z = std::lerp(lo, hi, t);
                glm::dvec2 mid;
                if (!Limits(shell, wall, rails, z, mid)) {
                    return MeshStatus::PRECISION;
                }
                for (int k = 0; k < 2; ++k) {
                    const auto chord = (1. - t) * r(lo) * radial(a[k]) + t * r(hi) * radial(b[k]);
                    deviation = std::max(deviation, glm::length(chord - r(z) * radial(mid[k])));
                }
            }
            if (span > .32 * angle || deviation > .8 * options.tolerance_) {
                extra.push_back(std::midpoint(lo, hi));
            }
            drift = std::max(drift, span);
            error = std::max(error, deviation);
        }
        if (extra.empty()) {
            break;
        }
        v.insert(v.end(), extra.begin(), extra.end());
        Order(v, wall.height_);
    }

    /*
     * At the interpolated height the radius is affine. A convex combination
     * of the three radial vectors therefore misses the cone by at most
     * R * (1 - cos(span/2)), bounded above by R * span² / 8.
     */
    const auto intervals = std::ceil(maximum / (angle - drift));
    if (!(intervals >= 1. && intervals <= 65535.)) {
        return MeshStatus::BUDGET;
    }
    /*
     * Reuse a finer existing partition when a neighboring tensor introduces
     * new rows. Overlaying two almost identical uniform grids creates slivers.
     */
    double widest = u.empty() ? 1. : 0.;
    for (std::size_t i = 1; i < u.size(); ++i) {
        widest = std::max(widest, u[i] - u[i - 1]);
    }
    if (u.empty() || widest * maximum > angle - drift) {
        for (unsigned i = 0; i <= unsigned(intervals); ++i) {
            u.push_back(i / intervals);
        }
        Order(u, 1.);
        widest = 1. / intervals;
    }
    grid.steps_ = {u.size() - 1, v.size() - 1};
    if (!grid.Fits(options)) {
        return MeshStatus::BUDGET;
    }
    auto& mesh = tile.mesh_;
    grid.Allocate(mesh, options);
    const auto normalScale = 1. / std::sqrt(1. + slope * slope);
    double     packing     = 0.;
    for (std::size_t j = 0; j < v.size(); ++j) {
        const auto center = (wall.origin_ - options.origin_) + v[j] * wall.z_;
        const auto limits = rows[j];
        for (std::size_t i = 0; i < u.size(); ++i) {
            const auto id        = j * u.size() + i;
            const auto direction = radial(std::lerp(limits.x, limits.y, u[i]));
            const auto point     = center + r(v[j]) * direction;
            mesh.positions_[id]  = glm::vec3(point);
            mesh.normals_[id]    = glm::vec3(normalScale * (direction - slope * wall.z_));
            mesh.uvs_[id]        = {u[i], v[j] / wall.height_};
            packing = std::max(packing, glm::distance(point, Point(mesh.positions_[id])));
        }
    }
    const auto span = drift + maximum * widest;
    mesh.deviation_ = packing + std::max(error, radius * span * span / 8.);
    return mesh.deviation_ <= options.tolerance_ ? MeshStatus::SUCCESS : MeshStatus::PRECISION;
}

}
