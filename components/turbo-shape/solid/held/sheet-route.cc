/**
 * @file sheet-route.cc
 * @brief Certifies translation paths and transports sketch sections across linear mitres.
 * @details Adapted from SMLib CreateByJoining and SolidCraft sweep_path.rs. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "sheet-route.h"
#include "solid/affine/orthogonal.h"
#include "solid/curve/joints.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/runtime/work-scope.h"
#include "solid/sketch/frame.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;
using Pole  = glm::dvec4;

/**
 * @brief Converts a validated positive-weight control to a spatial point.
 * @param h Homogeneous control.
 * @return Euclidean position.
 */
Point Cartesian(Pole h) {
    return Point(h) / h.w;
}

/**
 * @brief Keeps a straight composite run on one support, retaining every interior knot.
 * @param curves Private spline storage in original source order.
 * @param cycle Consecutive polynomial lines with cumulative knots.
 * @return True when each run is a valid clamped spline.
 */
bool StraightRuns(std::vector<Curve>& curves, SweepProfile::Cycle& cycle) {
    std::size_t next = 0;
    for (std::size_t i = 0; i < cycle.size();) {
        auto&       first   = curves[cycle[i].first];
        const auto  start   = first.Controls();
        const auto  tangent = Point(start[1] - start[0]);
        auto        last    = start.back();
        std::size_t end     = i + 1;
        while (end < cycle.size()) {
            const auto poles = curves[cycle[end].first].Controls();
            const auto delta = Point(poles.back() - poles.front());
            if (poles.front() != last || glm::cross(tangent, delta) != Point(0.) ||
                !(glm::dot(tangent, delta) > 0.)) {
                break;
            }
            last = poles.back();
            ++end;
        }
        if (end > i + 1) {
            std::vector<Pole>   poles;
            std::vector<double> knots;
            poles.reserve(end - i + 1);
            knots.reserve(end - i + 3);
            poles.push_back(start.front());
            knots.assign(2, first.Space().Range().x);
            for (std::size_t j = i; j < end; ++j) {
                const auto& line = curves[cycle[j].first];
                poles.push_back(line.Controls().back());
                knots.push_back(line.Space().Range().y);
            }
            knots.push_back(knots.back());
            auto basis = Basis::Adopt(1, std::move(knots));
            if (!basis) {
                return false;
            }
            auto joined = Curve::Adopt(std::move(*basis), std::move(poles));
            if (!joined) {
                return false;
            }
            first = std::move(*joined);
        }
        cycle[next++] = cycle[i];
        i             = end;
    }
    cycle.resize(next);
    return true;
}

/**
 * @brief Restores the common degree and cumulative knots of CreateByJoining before trimming.
 * @param profile Private clamped sections, grouped by input chain.
 * @return True if all spans retain a representable knot interval.
 */
bool CompositeDomains(SweepProfile& profile) {
    for (auto& cycle : profile.chains_) {
        if (cycle.size() == 1) {
            continue;
        }
        unsigned degree = 0;
        for (const auto& entry : cycle) {
            degree = std::max(degree, profile.curves_[entry.first].Space().Degree());
        }
        double end = profile.curves_[cycle.front().first].Space().Range().x;
        for (const auto& entry : cycle) {
            if (WorkScope::Cancelled()) {
                return false;
            }
            auto& curve = profile.curves_[entry.first];
            if (curve.Space().Degree() != degree) {
                auto raised = ElevateDegree(curve, degree);
                if (!raised) {
                    return false;
                }
                curve = std::move(*raised);
            }
            const auto knots = curve.Space().Knots();
            const auto shift = end - knots.front();
            if (shift != 0.) {
                std::vector<double> shifted(knots.begin(), knots.end());
                for (auto& t : shifted) {
                    t += shift;
                }
                auto basis = Basis::Adopt(degree, std::move(shifted));
                if (!basis) {
                    return false;
                }
                const auto points = curve.Controls();
                auto       next   = Curve::Adopt(std::move(*basis), {points.begin(), points.end()});
                if (!next) {
                    return false;
                }
                curve = std::move(*next);
            }
            end = curve.Space().Range().y;
        }
        if (degree == 1 && !StraightRuns(profile.curves_, cycle)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Bounds the angle of travel from the sketch normal by the rational control polygon.
 * @param curve Clamped positive-weight span.
 * @param direction Common oriented plane normal.
 * @param cosine Receives a lower bound on transverse speed divided by total speed.
 * @param depth Remaining subdivisions for inconclusive control polygons.
 * @return True only if station planes stay ordered over the entire path.
 */
bool Transverse(const Curve& curve, Point direction, double& cosine, unsigned depth) {
    const auto poles = curve.Controls();
    double     lower = cosine;
    for (std::size_t i = 1; i < poles.size(); ++i) {
        const auto edge   = Cartesian(poles[i]) - Cartesian(poles[i - 1]);
        const auto speed  = glm::length(edge);
        const auto travel = glm::dot(direction, edge);
        if (!(travel > 1.e-10 * speed)) {
            if (!depth || WorkScope::Cancelled()) {
                return false;
            }
            const auto range = curve.Space().Range();
            const auto parts = curve.Split(std::midpoint(range.x, range.y));
            return parts && Transverse(parts->first, direction, cosine, depth - 1) &&
                   Transverse(parts->second, direction, cosine, depth - 1);
        }
        lower = std::min(lower, travel / speed);
    }
    cosine = lower;
    return true;
}

/**
 * @brief Checks regularity and bounds each path before any tensor allocation.
 * @param curve A single input span.
 * @param magnitude Updates the coordinate bound.
 * @return True for a continuous, positive clamped curve.
 */
bool Regular(const Curve& curve, double& magnitude) {
    if (!curve.Space().IsClamped() || curve.Controls().size() > 4096) {
        return false;
    }
    const auto knots  = curve.Space().Knots();
    const auto degree = curve.Space().Degree();
    for (std::size_t i = degree + 1; i < curve.Space().Count(); ++i) {
        if (knots[i] == knots[i - degree]) {
            return false;
        }
    }
    for (const auto p : curve.Controls()) {
        if (!(p.w > 0.) || !Finite(Cartesian(p))) {
            return false;
        }
        magnitude = std::max(magnitude, glm::length(Cartesian(p)));
    }
    return true;
}
}

/**
 * @brief Validates all sweeps sharing this path before any wall can be published.
 * @param profile Spatial profile with vertex residuals.
 * @param path Clamped trajectory pieces.
 * @param frame Section transport.
 * @return True when the profile and route both have positive clearance.
 */
bool SheetRoute::Read(SweepProfile& profile, std::span<const Curve> path, SweepFrame frame) {
    if (path.empty() || path.size() > 1000 || profile.curves_.size() > 262144 / path.size() ||
        (frame != SweepFrame::FOLLOW && frame != SweepFrame::TRANSLATE) ||
        !CompositeDomains(profile)) {
        return false;
    }
    follow_               = frame == SweepFrame::FOLLOW;
    const auto& chart     = profile.chart_;
    const auto  span      = glm::distance(chart.low_, chart.high_);
    double      magnitude = std::max(glm::length(chart.low_), glm::length(chart.high_));
    std::size_t section = 0, length = 0;
    for (const auto& curve : profile.curves_) {
        section += curve.Controls().size();
    }
    for (const auto& curve : path) {
        if (WorkScope::Cancelled() || !Regular(curve, magnitude) ||
            (follow_ && curve.Controls().size() != 2)) {
            return false;
        }
        length += curve.Controls().size();
    }
    if (section > (1u << 22) / length) {
        return false;
    }
    auto         normal   = PlaneNormal(chart.frame_);
    const double rounding = 256. * std::numeric_limits<double>::epsilon() * (1. + magnitude);
    if (!(span > rounding) || !Unitize(normal)) {
        return false;
    }
    const auto first    = Cartesian(path.front().Controls().front());
    auto       previous = first;
    if (glm::dot(Cartesian(path.front().Controls().back()) - first, normal) < 0.) {
        normal = -normal;
    }
    const bool mitres = follow_ && path.size() > 1;
    double     cosine = 1.;
    if (!mitres) {
        rails_.resize(path.size());
    }
    for (std::size_t i = 0; i < path.size(); ++i) {
        const auto& curve = path[i];
        const auto  poles = curve.Controls();
        const auto  a = Cartesian(poles.front()), b = Cartesian(poles.back());
        if (!(glm::distance(previous, a) <= rounding && glm::distance(a, b) > rounding)) {
            return false;
        }
        if (!mitres &&
            (!Transverse(curve, normal, cosine, 12) || !rails_[i].Prepare(curve, first) ||
             !(glm::dot(b - a, normal) > rounding))) {
            return false;
        }
        previous = b;
    }
    tolerance_       = rounding + profile.residual_;
    const auto error = tolerance_ / cosine;
    if (!profile.Check(span / 1024., error) && !profile.Check(span / 65536., error)) {
        return false;
    }
    limit_ = cosine * profile.limit_;
    if (mitres && !Corners(profile, path)) {
        return false;
    }
    tolerance_ *= stretch_;
    return limit_ > tolerance_;
}

/**
 * @brief Transports each station through the turn bisector and verifies the resulting slabs.
 * @param profile Disjoint section chains.
 * @param path Connected straight path pieces.
 * @return True when all clipped walls advance and only adjacent strips can meet.
 */
bool SheetRoute::Corners(const SweepProfile& profile, std::span<const Curve> path) {
    std::vector<PathStation> stations;
    stations.reserve(path.size() + 1);
    const auto& plane  = profile.chart_.frame_;
    auto        normal = PlaneNormal(plane);
    if (!Unitize(normal)) {
        return false;
    }
    for (const auto& line : path) {
        const auto a = Cartesian(line.Controls().front()), b = Cartesian(line.Controls().back());
        auto       t = b - a;
        if (!Unitize(t)) {
            return false;
        }
        if (stations.empty()) {
            if (glm::length(glm::cross(t, normal)) > 1.e-10 ||
                std::abs(glm::dot(a - plane.origin_, normal)) > tolerance_) {
                return false;
            }
            stations.push_back({a, t});
        } else {
            auto&      joint = stations.back();
            const auto sum = joint.tangent_ + t, delta = t - joint.tangent_;
            const auto width = glm::length(sum);
            if (!(width > 2. * std::sin(5.e-4))) {
                return false;
            }
            if (glm::length(delta) > 1.e-12) {
                joint.tangent_  = sum / width;
                joint.across_   = glm::normalize(delta);
                joint.excess_   = 2. / width - 1.;
                joint.outgoing_ = t;
                stretch_        = std::max(stretch_, 2. / width);
            }
        }
        stations.push_back({b, t, stations.back().length_ + glm::distance(a, b)});
    }
    maps_ = PlaceSections(stations, normal, {});
    if (maps_.size() != stations.size()) {
        return false;
    }

    const double                      epsilon = tolerance_ * stretch_;
    std::vector<std::array<Point, 2>> boxes;
    boxes.reserve(path.size());
    for (std::size_t i = 0; i < path.size(); ++i) {
        if (WorkScope::Cancelled()) {
            return false;
        }
        const auto& a = stations[i];
        const auto& b = stations[i + 1];
        const auto  t = glm::normalize(b.point_ - a.point_);
        Point       low(std::numeric_limits<double>::max()), high = -low;
        for (const auto& c : profile.curves_) {
            for (const auto h : c.Controls()) {
                const auto p = Point(maps_[i] * h) / h.w, q = Point(maps_[i + 1] * h) / h.w;
                const auto gap = std::min(
                    glm::dot(b.point_ - p, b.tangent_), glm::dot(q - a.point_, a.tangent_));
                if (!(gap > epsilon && glm::dot(q - p, t) > epsilon &&
                      glm::length(glm::cross(q - p, t)) <= epsilon)) {
                    return false;
                }
                low    = glm::min(low, glm::min(p, q));
                high   = glm::max(high, glm::max(p, q));
                limit_ = std::min(limit_, .25 * gap);
            }
        }
        for (std::size_t j = 0; j + 1 < i; ++j) {
            const auto d   = glm::max(boxes[j][0] - high, low - boxes[j][1]);
            const auto gap = std::max({d.x, d.y, d.z});
            if (!(gap > epsilon)) {
                return false;
            }
            limit_ = std::min(limit_, .25 * gap);
        }
        boxes.push_back({low, high});
    }
    return true;
}

/**
 * @brief Joins the two trimmed stations as a ruled surface in profile order.
 * @param curve Initial profile edge.
 * @param span Linear run between successive mitres.
 * @return Tensor with a ruled U direction and the original V knots.
 */
Surface SheetRoute::Mitre(const Curve& curve, std::size_t span) const {
    Tensor net{
        {*Basis::Uniform(1), curve.Space()},
        {}
    };
    net.controls_.reserve(2 * curve.Controls().size());
    for (auto h : curve.Controls()) {
        net.controls_.push_back(maps_[span] * h);
        net.controls_.push_back(maps_[span + 1] * h);
    }
    return Surface::Nurbs(std::move(net));
}

}
