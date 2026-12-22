/**
 * @file fan-clearance.cc
 * @brief Restricts floating-point clearance edits to the ends of incident edges.
 */

#include "repair.h"
#include "triangle-repair.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace XOS::TS::SoupDoctor::Detail {
namespace {

/**
 * @brief Finds a representable sample close to the measured segment.
 * @param origin End of the edge affected by clearance.
 * @param end Fixed endpoint.
 * @return Rounded position minimizing transverse drift over a narrow range of strip widths.
 */
glm::vec3 StripSample(const Point& origin, const Point& end) {
    /*
     * On translated parts a fixed fraction can round sideways by a whole
     * wall tolerance. Minimize squared perpendicular error before splitting.
     */
    const auto axis   = end - origin;
    glm::vec3  sample = origin;
    double     best   = std::numeric_limits<double>::infinity();
    for (unsigned step = 16; step <= 32; ++step) {
        const glm::vec3 point = origin + axis * (double(step) / 1024.);
        const auto      cross = glm::cross(Point(point) - origin, axis);
        const auto      error = glm::dot(cross, cross);
        if (error < best && Point(point) != origin && Point(point) != end) {
            best   = error;
            sample = point;
            if (!best) {
                break;
            }
        }
    }
    return sample;
}

/**
 * @brief Adds a narrow strip next to each coincident vertex fan.
 * @param source Closed working surface before clearance.
 * @param marked One entry per original working vertex.
 * @param trial Private candidate retaining every source face owner.
 * @return False for multiple runs, unsupported cap attributes or collapsed edges.
 */
bool Refine(const PolygonMap& source, const std::vector<bool>& marked, PolygonMap& trial) {
    std::unordered_map<uint64_t, uint32_t> samples;
    trial.points_  = source.points_;
    trial.length_  = source.length_;
    trial.lengths_ = source.lengths_;
    trial.area_    = source.area_;
    trial.polygons_.reserve(source.polygons_.size());
    for (const auto& polygon : source.polygons_) {
        const auto& [owner, ring] = polygon;
        if (std::ranges::none_of(ring, [&](auto v) { return marked[v]; })) {
            trial.polygons_.push_back(polygon);
            continue;
        }
        if (owner == UINT32_MAX) {
            return false;
        }
        Ring     outer, strip;
        unsigned changes = 0;
        auto     a       = ring.back();
        for (auto b : ring) {
            if (marked[a] != marked[b]) {
                if (++changes > 2) {
                    return false;
                }
                const auto start = marked[a] ? a : b, end = marked[a] ? b : a;
                const auto key = (uint64_t(start) << 32) | end;
                if (trial.points_.size() >= UINT32_MAX) {
                    return false;
                }
                const auto [it, inserted] = samples.emplace(key, trial.points_.size());
                if (inserted) {
                    const Point p = source.points_[start], q = source.points_[end];
                    trial.points_.push_back(StripSample(p, q));
                }
                outer.push_back(it->second);
                strip.push_back(it->second);
            }
            (marked[b] ? strip : outer).push_back(b);
            a = b;
        }
        if (changes != 2 || strip.size() < 3 || outer.size() < 3) {
            return false;
        }
        trial.polygons_.push_back({owner, std::move(outer)});
        trial.polygons_.push_back({owner, std::move(strip)});
    }
    return true;
}

}

/**
 * @brief Separates coincident fans when a float coordinate step exceeds the usual motion budget.
 * @param map Original candidate, replaced only after the entire trial is certified.
 * @param geometry Contact index updated on success.
 * @param options Individual tolerances including the user supplied deviation bound.
 * @param triangular Require every generated strip to be a triangle mesh.
 * @param marked Contact vertices with separate topological fans.
 * @param shifts Permitted local directions before single-precision rounding.
 * @param shortest Shortest incident edge at each vertex.
 * @param details Accumulated displacement counts and maximum accepted displacement.
 * @return True for a closed, nondegenerate trial without any remaining contact.
 */
bool RefineFans(
    PolygonMap&                                 map,
    Geometry&                                   geometry,
    const Options&                              options,
    bool                                        triangular,
    const std::vector<bool>&                    marked,
    std::span<const std::pair<uint32_t, Point>> shifts,
    std::span<const double>                     shortest,
    RepairDetails&                              details) {
    if (options.contact_clearance_ >= 0 || shifts.empty() ||
        shifts.size() != size_t(std::ranges::count(marked, true))) {
        return false;
    }

    std::vector<Point> steps;
    steps.reserve(shifts.size());
    bool coarse = false;
    for (const auto& [v, d] : shifts) {
        const auto p         = map.points_[v];
        const auto direction = glm::normalize(d);
        double     unit      = 0;
        for (unsigned axis = 0; axis < 3; ++axis) {
            if (std::abs(direction[axis]) < .25) {
                continue;
            }
            const auto next = std::nextafter(
                p[axis],
                std::copysign(std::numeric_limits<float>::infinity(), float(direction[axis])));
            unit = std::max(unit, std::abs(double(next) - p[axis]));
        }
        if (!std::isfinite(unit)) {
            return false;
        }
        coarse |= unit > map.Length(v) * .25;
        steps.push_back(direction * std::max(unit, map.Length(v) * .25));
    }
    if (!coarse) {
        return false;
    }

    PolygonMap trial;
    if (!Refine(map, marked, trial)) {
        return false;
    }
    std::vector<Polygon> original;
    if (triangular) {
        original.swap(trial.polygons_);
    }
    for (double multiplier : {2., 3., 4., 6., 8.}) {
        double largest = 0;
        for (size_t i = 0; i < shifts.size(); ++i) {
            const auto  v       = shifts[i].first;
            const Point origin  = map.points_[v];
            trial.points_[v]    = glm::vec3(origin + steps[i] * multiplier);
            const auto distance = glm::length(Point(trial.points_[v]) - origin);
            if (distance > std::min(
                               options.max_deviation_,
                               shortest[v] * std::min(.001, options.max_local_motion_))) {
                return false;
            }
            largest = std::max(largest, distance);
        }
        if (triangular) {
            trial.polygons_ = original;
            if (!SplitFragments(trial)) {
                continue;
            }
        }
        Geometry index;
        Report   scan;
        if (!index.Build(trial, scan, ContactQuery::FIRST) || !scan.intersections_.empty() ||
            !scan.degenerate_faces_.empty() || !scan.degenerate_edges_.empty()) {
            continue;
        }
        map.points_.swap(trial.points_);
        map.source_vertices_.resize(map.points_.size(), UINT32_MAX);
        map.polygons_.swap(trial.polygons_);
        geometry = std::move(index);
        for (const auto& shift : shifts) {
            const auto v      = shift.first;
            const auto motion = glm::distance(Point(map.points_[v]), Point(trial.points_[v]));
            details.max_local_motion_ = std::max(details.max_local_motion_, motion / shortest[v]);
        }
        details.moved_vertices_ += shifts.size();
        details.max_displacement_ = std::max(details.max_displacement_, largest);
        return true;
    }
    return false;
}

}
