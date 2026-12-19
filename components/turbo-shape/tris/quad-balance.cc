/**
 * @file quad-balance.cc
 * @brief Redistributes surface samples without changing edge incidence or loop order.
 */

#include "quad-balance.h"
#include "quad-resample.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {

/**
 * @brief Measures intrinsic turning, deviation from right angles, and diagonal vector area.
 * @param mesh Original or fitted closed layout.
 * @param report Corresponding cell measurements.
 */
LayoutQuality::LayoutQuality(const Soup& mesh, const QuadReport& report)
    : bend_(TrackBending(mesh)), cells_(report) {
    const auto p       = mesh.Vertices().View();
    const auto indices = mesh.FacesIndices().View();
    double     sum = 0, squares = 0;
    for (size_t i = 0; i < indices.size(); i += 4) {
        const auto   q    = indices.subspan(i, 4);
        const Vec    a    = Vec(p[q[2]]) - Vec(p[q[0]]);
        const Vec    b    = Vec(p[q[3]]) - Vec(p[q[1]]);
        const double area = glm::length(glm::cross(a, b));
        sum += area;
        squares += area * area;
        for (size_t j = 0; j < 4; ++j) {
            const Vec    u      = Vec(p[q[(j + 1) % 4]]) - Vec(p[q[j]]);
            const Vec    v      = Vec(p[q[(j + 3) % 4]]) - Vec(p[q[j]]);
            const double cosine = glm::dot(u, v) / (glm::length(u) * glm::length(v));
            const double angle  = std::asin(std::clamp(cosine, -1., 1.));
            skew_ += angle * angle;
        }
    }
    skew_ /= indices.size();
    projected_cv_ = std::sqrt(std::max(0., squares * mesh.FacesCount() / (sum * sum) - 1.));
}

/**
 * @brief Compares cell bounds at equal importance before evaluating the aggregate shape gain.
 * @param mesh Proposed closed placement.
 * @param report Cell statistics of the proposal.
 * @return True when no measured layout quantity worsens.
 */
bool LayoutQuality::Allows(const Soup& mesh, const QuadReport& report) const {
    constexpr double kRoundoff = 5.e-8;
    if (report.edge_cv_ > cells_.edge_cv_ + kRoundoff ||
        report.area_cv_ > cells_.area_cv_ + kRoundoff ||
        report.min_jacobian_ + kRoundoff < cells_.min_jacobian_ ||
        report.max_aspect_ > cells_.max_aspect_ + kRoundoff) {
        return false;
    }
    const LayoutQuality next(mesh, report);
    return next.bend_ <= bend_ + kRoundoff && next.skew_ <= skew_ + kRoundoff &&
           next.projected_cv_ <= projected_cv_ + kRoundoff;
}

/**
 * @brief Compares completed layouts on an unstructured periodic input.
 * @param original Unreduced triangles.
 * @param source Projection tree for shape checks.
 * @param seed Previously accepted output.
 * @param before Audit of the seed.
 * @param result Proposed regular output.
 * @param after Audit of the regular grid.
 * @return Whether the grid removes poles without losing shape or cell quality.
 */
bool PreferCover(
    const Field&             original,
    const TriangleProjector& source,
    const Soup&              seed,
    const QuadReport&        before,
    const Soup&              result,
    const QuadReport&        after) {
    if (after.irregular_vertices_ || !before.irregular_vertices_ ||
        after.source_error_ > before.source_error_ || after.result_error_ > before.result_error_ ||
        after.volume_error_ > std::max(1.e-6, before.volume_error_) ||
        !LayoutQuality(seed, before).Allows(result, after)) {
        return false;
    }

    /*
     * Check both sampling densities. The regular grid may have fewer
     * cells than the seed, so compare distances in model space.
     */
    const auto error = [&](const Soup& mesh) {
        QuadReport audit;
        audit.max_error_ = before.max_error_;
        double rms       = 0;
        return Audit(original, source, mesh, true, 1., audit, &rms)
                   ? rms
                   : std::numeric_limits<double>::quiet_NaN();
    };
    if (!(error(result) <= error(seed))) {
        return false;
    }
    const auto a = MeasureDense(original, source, seed), b = MeasureDense(original, source, result);
    return a && b && b->source_ <= a->source_ && b->result_ <= a->result_ && b->rms_ <= a->rms_;
}

/**
 * @brief Reduces differences in cell area and corner angle in the local tangent planes.
 * @param mesh Mesh with fixed connectivity and independently owned coordinates.
 * @param floor Lower bound of the original corner sines.
 * @param passes Number of iterations.
 * @return Whether the result remains finite for subsequent certification.
 */
bool BalanceLayout(Soup& mesh, double floor, unsigned passes) {
    auto                  points = mesh.Vertices().View();
    const auto            ids    = mesh.FacesIndices().View();
    const auto            n      = points.size();
    std::vector<Vec>      displacement(n), normals(n);
    std::vector<double>   length(n);
    std::vector<unsigned> degree(n);
    for (auto v : ids) {
        ++degree[v];
    }
    for (unsigned pass = 0; pass < passes; ++pass) {
        std::fill(displacement.begin(), displacement.end(), Vec(0));
        std::fill(normals.begin(), normals.end(), Vec(0));
        std::fill(length.begin(), length.end(), std::numeric_limits<double>::max());
        double areaSum = 0, squares = 0;
        for (size_t i = 0; i < ids.size(); i += 4) {
            const auto   q    = ids.subspan(i, 4);
            const Vec    ac   = Vec(points[q[2]]) - Vec(points[q[0]]);
            const Vec    bd   = Vec(points[q[3]]) - Vec(points[q[1]]);
            const double area = glm::length(glm::cross(ac, bd));
            areaSum += area;
            squares += area * area;
        }
        if (!(areaSum > 0 && squares > 0)) {
            return false;
        }
        /*
         * The derivative of normalized area variance changes sign at
         * sum(area^2) / sum(area). A corner's area derivative is
         * perpendicular to the segment joining its two neighbors.
         */
        const double target = squares / areaSum;
        for (size_t i = 0; i < ids.size(); i += 4) {
            const auto   q     = ids.subspan(i, 4);
            const Vec    ac    = Vec(points[q[2]]) - Vec(points[q[0]]);
            const Vec    bd    = Vec(points[q[3]]) - Vec(points[q[1]]);
            const Vec    cross = glm::cross(ac, bd);
            const double area  = glm::length(cross);
            if (!(area > 0)) {
                return false;
            }
            const Vec    normal   = cross / area;
            const double pressure = std::clamp(1. - area / target, -.6, .6);
            for (size_t j = 0; j < 4; ++j) {
                const auto   a = q[j], b = q[(j + 1) % 4], d = q[(j + 3) % 4];
                const Vec    u = Vec(points[b]) - Vec(points[a]);
                const Vec    v = Vec(points[d]) - Vec(points[a]);
                const double s = glm::length(u), t = glm::length(v);
                if (!(s > 0 && t > 0)) {
                    return false;
                }
                normals[a] += normal;
                length[a] = std::min({length[a], s, t});
                displacement[a] += .13 * pressure * glm::cross(u - v, normal);

                /*
                 * Differentiate the squared cosine of each corner,
                 * increasing its weight near the worst permitted corner.
                 */
                const Vec    x = u / s, y = v / t;
                const double cosine    = glm::dot(x, y);
                const double sine      = glm::dot(glm::cross(x, y), normal);
                const double stiffness = sine < floor + .01 ? .56 : .33;
                const double gain      = stiffness * cosine * std::min(s * s, t * t);
                const Vec    moveB     = (gain / s) * (y - cosine * x);
                const Vec    moveD     = (gain / t) * (x - cosine * y);
                displacement[a] += moveB + moveD;
                displacement[b] -= moveB;
                displacement[d] -= moveD;
            }
        }
        for (size_t i = 0; i < n; ++i) {
            const double scale = glm::length(normals[i]);
            if (!(scale > 0) || !degree[i]) {
                return false;
            }
            const Vec normal = normals[i] / scale;
            auto      delta  = displacement[i] / double(degree[i]);
            delta -= glm::dot(delta, normal) * normal;
            const double distance = glm::length(delta);
            if (!std::isfinite(distance)) {
                return false;
            }
            if (distance > .04 * length[i]) {
                delta *= .04 * length[i] / distance;
            }
            points[i] = glm::vec3(Vec(points[i]) + delta);
        }
    }
    return true;
}
}
