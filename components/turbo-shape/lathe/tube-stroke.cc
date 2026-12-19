/**
 * @file tube-stroke.cc
 * @brief Converts 3D strokes to editable tube controls and projects them onto a target.
 */

#include "tube.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include <glm/geometric.hpp>

namespace XOS::TS::Lathe {

namespace {

/**
 * @brief Checks all coordinates before accepting user or projection data.
 * @param point Coordinate in object space.
 * @return True for three finite values.
 */
bool Finite(glm::vec3 point) {
    return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
}

}

/**
 * @brief Simplifies a sampled polyline using iterative Douglas-Peucker subdivision.
 * @param samples Points captured in path order.
 * @param radius Radius copied to every retained control.
 * @param tolerance Object-space tolerance for the control polygon.
 * @param closed Include the last-to-first interval without retaining a duplicate seam.
 * @return Simplified controls or an empty vector on invalid input.
 */
std::vector<TubePoint>
Tube::Stroke(std::span<const glm::vec3> samples, float radius, float tolerance, bool closed) {
    if (!(radius > 0 && std::isfinite(radius)) || !(tolerance >= 0 && std::isfinite(tolerance))) {
        return {};
    }
    std::vector<glm::vec3> points;
    points.reserve(samples.size());
    for (auto p : samples) {
        if (!Finite(p)) {
            return {};
        }
        if (points.empty() || p != points.back()) {
            points.push_back(p);
        }
    }
    if (closed && points.size() > 1 && points.front() == points.back()) {
        points.pop_back();
    }
    const size_t minimum = closed ? 3 : 2;
    if (points.size() < minimum) {
        return {};
    }

    const size_t               count = points.size();
    std::vector<unsigned char> keep(count + closed, tolerance == 0);
    if (tolerance > 0) {
        if (closed) {
            points.push_back(points.front());
        }
        keep.front() = keep.back() = 1;
        std::vector<std::pair<size_t, size_t>> pending{
            {0, points.size() - 1}
        };
        while (!pending.empty()) {
            const auto [first, last] = pending.back();
            pending.pop_back();
            const glm::dvec3 a(points[first]);
            const auto       axis    = glm::dvec3(points[last]) - a;
            const double     squared = glm::dot(axis, axis);
            double           peak    = double(tolerance) * tolerance;
            size_t           split   = first;
            for (size_t i = first + 1; i < last; ++i) {
                const auto   delta = glm::dvec3(points[i]) - a;
                const double t = squared ? std::clamp(glm::dot(delta, axis) / squared, 0., 1.) : 0.;
                const auto   difference = delta - axis * t;
                const double error      = glm::dot(difference, difference);
                if (error > peak) {
                    peak  = error;
                    split = i;
                }
            }
            if (split != first) {
                keep[split] = 1;
                pending.emplace_back(first, split);
                pending.emplace_back(split, last);
            }
        }
    }
    std::vector<TubePoint> controls;
    controls.reserve(std::count(keep.begin(), keep.end(), 1));
    for (size_t i = 0; i < count; ++i) {
        if (keep[i]) {
            controls.push_back({points[i], radius});
        }
    }
    if (controls.size() < minimum) {
        return {};
    }
    return controls;
}

/**
 * @brief Applies a projected stroke only after the last hit has been validated.
 * @param path Editable control polygon.
 * @param project Client-supplied view ray or nearest surface query.
 * @param offset Signed displacement in radii along the normalized target normal.
 * @return False on any miss, non-finite coordinate or collapsed segment.
 */
bool Tube::Snap(
    std::span<TubePoint>                                          path,
    const std::function<bool(glm::vec3, glm::vec3&, glm::vec3&)>& project,
    float                                                         offset) {
    if (path.empty() || !project || !std::isfinite(offset)) {
        return false;
    }
    std::vector<glm::vec3> staged;
    staged.reserve(path.size());
    for (const auto& point : path) {
        glm::vec3 hit(0), normal(0);
        if (!(point.radius_ > 0 && std::isfinite(point.radius_)) || !Finite(point.position_) ||
            !project(point.position_, hit, normal) || !Finite(hit) || !Finite(normal) ||
            normal == glm::vec3(0)) {
            return false;
        }
        const glm::vec3 position(
            glm::dvec3(hit) +
            glm::normalize(glm::dvec3(normal)) * (double(offset) * point.radius_));
        if (!Finite(position) || (!staged.empty() && staged.back() == position)) {
            return false;
        }
        staged.push_back(position);
    }
    for (size_t i = 0; i < path.size(); ++i) {
        path[i].position_ = staged[i];
    }
    return true;
}

}
