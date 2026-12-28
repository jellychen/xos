/**
 * @file pipe-geometry.cc
 * @brief Cleans and samples pipe chains and computes junction cutbacks.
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
#include <numbers>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

using Path = PipeGeometry::Path;

/**
 * @brief Accumulates successive segment lengths in input order.
 * @param points Borrowed centerline.
 * @return Total arc distance, or no value for invalid data.
 */
std::optional<double> Length(Path points) noexcept {
    if (points.size() < 2 || points.size() > Detail::kPipeSamples) {
        return {};
    }
    double sum = 0.;
    for (std::size_t i = 1; i < points.size(); ++i) {
        sum += glm::length(points[i] - points[i - 1]);
    }
    if (!std::isfinite(sum)) {
        return {};
    }
    return sum;
}

/**
 * @brief Interpolates without changing the subtraction order at chain joints.
 * @param points Validated centerline.
 * @param distance Arc length from the start.
 * @return Position at the target distance.
 */
glm::dvec3 At(Path points, double distance) noexcept {
    for (std::size_t i = 1; i < points.size(); ++i) {
        const auto   step   = points[i] - points[i - 1];
        const double length = glm::length(step);
        if (distance <= length && length > 0.) {
            return points[i - 1] + step * std::clamp(distance / length, 0., 1.);
        }
        distance -= length;
    }
    return points.back();
}

}

/**
 * @brief Removes repeated samples and shares nearby endpoints in source order.
 * @param paths One to 128 chains with at most 32768 samples in total.
 * @return An independently owned network or no value for invalid paths.
 */
std::optional<PreparedPaths> PipeGeometry::PrepareNetwork(std::span<const Path> paths) {
    if (paths.empty() || paths.size() > Detail::kPipePaths) {
        return {};
    }
    PreparedPaths result;
    result.paths_.reserve(paths.size());
    result.nodes_.reserve(2 * paths.size());
    result.ends_.reserve(paths.size());
    std::size_t available = Detail::kPipeSamples;
    for (const auto source : paths) {
        if (source.size() < 2 || source.size() > available) {
            return {};
        }
        available -= source.size();
        auto& path = result.paths_.emplace_back();
        path.reserve(source.size());
        for (auto p : source) {
            if (!Detail::Finite(p) || glm::length(p) > 100000.) {
                return {};
            }
            if (path.empty() || glm::length(p - path.back()) > 1.e-10) {
                path.push_back(p);
            }
        }
        const auto length = Length(path);
        if (!length || *length < Detail::kPipeJoin) {
            return {};
        }
        auto& ends = result.ends_.emplace_back();
        for (unsigned i = 0; i < 2; ++i) {
            auto&      point = i == 0 ? path.front() : path.back();
            auto&      nodes = result.nodes_;
            const auto found = std::find_if(nodes.begin(), nodes.end(), [&](glm::dvec3 p) {
                return glm::length(p - point) <= Detail::kPipeJoin;
            });
            ends[i]          = static_cast<std::size_t>(found - nodes.begin());
            if (found == nodes.end()) {
                nodes.push_back(point);
            } else {
                point = *found;
            }
        }
    }
    return result;
}

/**
 * @brief Allocates intervals to the widest segment chain and interpolates along arc length.
 * @param paths Ordered pairs of path views and forward traversal flags.
 * @param average Target intervals per chain, from one through twenty.
 * @param minimum Minimum number of intervals, up to three.
 * @return One sampled chain without repeated joints, or no value for invalid input.
 */
std::optional<std::vector<glm::dvec3>> PipeGeometry::Sample(
    std::span<const OrientedPath> paths,
    std::size_t                   average,
    std::size_t                   minimum) {
    if (paths.empty() || paths.size() > Detail::kPipePaths || average < 1 || average > 20 ||
        minimum > 3) {
        return {};
    }
    std::array<double, Detail::kPipePaths>      lengths;
    std::array<std::size_t, Detail::kPipePaths> counts;
    std::size_t                                 available = Detail::kPipeSamples;
    double                                      total     = 0.;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        const auto points = paths[i].first;
        if (points.size() > available) {
            return {};
        }
        available -= points.size();
        const auto length = Length(points);
        if (!length) {
            return {};
        }
        total += *length;
        lengths[i] = *length;
        counts[i]  = 1;
    }
    if (!std::isfinite(total) || total <= Detail::kPipeJoin) {
        return {};
    }
    const auto target = std::max(average * paths.size(), minimum);
    for (std::size_t j = paths.size(); j < target; ++j) {
        std::size_t best  = 0;
        double      width = lengths[0] / double(counts[0]);
        for (std::size_t i = 1; i < paths.size(); ++i) {
            const double candidate = lengths[i] / double(counts[i]);
            if (candidate > width) {
                best  = i;
                width = candidate;
            }
        }
        ++counts[best];
    }
    std::vector<glm::dvec3> result;
    result.reserve(target + 1);
    for (std::size_t i = 0; i < paths.size(); ++i) {
        const auto [points, forward] = paths[i];
        for (std::size_t j = i ? 1 : 0; j <= counts[i]; ++j) {
            const double t = double(j) / double(counts[i]);
            result.push_back(At(points, (forward ? t : 1. - t) * lengths[i]));
        }
    }
    return result;
}

/**
 * @brief Computes a common cutback from the narrowest angle and largest diameter.
 * @param chords Up to six terminal chords.
 * @return Cutback in model units, zero for an empty set, or no value on refusal.
 */
std::optional<double> PipeGeometry::Clearance(std::span<const PipeChord> chords) noexcept {
    if (chords.size() > 6) {
        return {};
    }
    std::array<glm::dvec3, 6> directions;
    double                    clearance = 0.;
    for (std::size_t i = 0; i < chords.size(); ++i) {
        const auto& [a, b, diameter] = chords[i];
        const auto chord             = b - a;
        const auto length            = glm::length(chord);
        if (!std::isfinite(length) || length <= 1.e-9 || !(diameter >= .1 && diameter <= 10000.)) {
            return {};
        }
        directions[i] = chord / length;
        clearance     = std::max(clearance, diameter * 1.1);
    }
    double     sine  = 1.;
    const auto limit = std::cos(10. * (std::numbers::pi / 180.));
    for (std::size_t i = 0; i < chords.size(); ++i) {
        for (std::size_t j = i + 1; j < chords.size(); ++j) {
            const auto dot = std::clamp(glm::dot(directions[i], directions[j]), -1., 1.);
            if (dot > limit) {
                return {};
            }
            sine = std::min(sine, std::sqrt((1. - dot) * .5));
        }
    }
    return clearance * std::max(.75 / sine, 1.);
}

/**
 * @brief Shortens a polyline by the two arc distances, retaining strictly interior samples.
 * @param points Centerline samples.
 * @param start Start cutback.
 * @param end End cutback.
 * @return Trimmed samples or no value if the cuts are invalid or consume at least 90 percent.
 */
std::optional<std::vector<glm::dvec3>>
PipeGeometry::Trim(std::span<const glm::dvec3> points, double start, double end) {
    if (!std::isfinite(start) || !std::isfinite(end) || start < 0. || end < 0.) {
        return {};
    }
    const auto total = Length(points);
    if (!total || start + end >= *total * .9) {
        return {};
    }
    std::vector<glm::dvec3> result;
    result.reserve(points.size());
    result.push_back(At(points, start));
    double walked = 0.;
    for (std::size_t i = 1; i < points.size(); ++i) {
        walked += glm::length(points[i] - points[i - 1]);
        if (walked > start + 1.e-9 && walked < *total - end - 1.e-9) {
            result.push_back(points[i]);
        }
    }
    result.push_back(At(points, *total - end));
    return result;
}

/**
 * @brief Orients a terminal tangent away from a junction without rescaling it.
 * @param tangent Forward direction along the branch.
 * @param end Terminal index, zero at the start and one at the end.
 * @return Outgoing vector or no value for an invalid tangent or terminal.
 */
std::optional<glm::dvec3> PipeGeometry::OutwardPort(glm::dvec3 tangent, std::size_t end) noexcept {
    if (end > 1 || !Detail::Finite(tangent) || glm::length(tangent) < 1.e-12) {
        return {};
    }
    return tangent * (end == 0 ? 1. : -1.);
}

}
