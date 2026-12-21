/**
 * @file revolve.cc
 * @brief Normalizes meridian sketches and rational curves before rotational construction.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "revolve.h"
#include "rotational-sweep.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point = glm::dvec3;

/**
 * @brief Selects the radial ray from the most distant point on the profile.
 * @param axis Requested rotation line.
 * @param points Finite world points of the sketch or control polygon.
 * @param frame Receives the zero-height plane.
 * @param epsilon Receives the positional noise floor.
 * @return True for a nondegenerate axis and a common meridian half-plane.
 */
bool Placement(
    const RotationAxis&    axis,
    std::span<const Point> points,
    PlaneForm&             frame,
    double&                epsilon) {
    const auto length = glm::length(axis.direction_);
    if (!(length > 1.e-12 && std::isfinite(length))) {
        return false;
    }
    const auto z      = axis.direction_ / length;
    double     extent = 0., scale = glm::length(axis.origin_);
    frame.origin_ = axis.origin_;
    for (const auto p : points) {
        const auto d    = p - frame.origin_;
        const auto side = glm::cross(z, d);
        const auto r    = glm::length(side);
        if (!std::isfinite(r)) {
            return false;
        }
        scale = std::max(scale, glm::length(p));
        if (r > extent) {
            frame.dv_ = side / r;
            extent    = r;
        }
    }
    epsilon = 128. * std::numeric_limits<double>::epsilon() * scale;
    if (!(extent > epsilon)) {
        return false;
    }
    frame.du_ = glm::cross(frame.dv_, z);
    for (const auto p : points) {
        const auto d = p - frame.origin_;
        if (!(std::abs(glm::dot(d, frame.dv_)) <= epsilon && glm::dot(d, frame.du_) >= -epsilon)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Converts a checked point to signed height and nonnegative radius.
 * @param frame Rotation placement.
 * @param point World coordinate.
 * @param epsilon Roundoff allowance for points on the axis.
 * @return Local meridian coordinate.
 */
glm::dvec2 Local(const PlaneForm& frame, Point point, double epsilon) {
    const auto d = point - frame.origin_;
    const auto r = glm::dot(d, frame.du_);
    return {r <= epsilon ? 0. : r, glm::dot(d, glm::cross(frame.du_, frame.dv_))};
}
}

/**
 * @brief Validates the complete polygon including optional repeated closure.
 * @param profile Radius-height loop.
 * @param angle Radians.
 * @param base First radial direction and level-zero placement.
 * @return Oriented solid or an empty result.
 */
Body Revolve(std::span<const glm::dvec2> profile, double angle, const PlaneForm& base) {
    Detail::Section section;
    if (Detail::PrepareLoops(profile, {}, base, section) != BodyStatus::SUCCESS) {
        return {};
    }
    return Detail::RotationalSweep(section, angle);
}

/**
 * @brief Projects a placed sketch to a common half-plane of its axis.
 * @param sketch Input region with optional holes.
 * @param axis Rotation axis.
 * @param angle Positive angle in radians.
 * @return Closed sweep after verification.
 */
Body Revolve(const Region& sketch, const RotationAxis& axis, double angle) {
    Detail::Section source;
    if (Detail::PrepareLoops(sketch.outer_, sketch.holes_, sketch.frame_, source) !=
        BodyStatus::SUCCESS) {
        return {};
    }
    std::vector<Point> points;
    points.reserve(source.points_.size());
    const auto& f = source.frame_;
    for (const auto p : source.points_) {
        points.push_back(f.origin_ + p.x * f.du_ + p.y * f.dv_);
    }
    Region region;
    double epsilon;
    if (!Placement(axis, points, region.frame_, epsilon)) {
        return {};
    }
    for (unsigned l = 1; l < source.offsets_.size(); ++l) {
        auto& ring = l == 1 ? region.outer_ : region.holes_.emplace_back();
        for (auto i = source.offsets_[l - 1]; i < source.offsets_[l]; ++i) {
            auto p = Local(region.frame_, points[i], epsilon);
            if (!ring.empty() && std::abs(p.y - ring.back().y) <= epsilon) {
                p.y = ring.back().y;
            }
            ring.push_back(p);
        }
        if (std::abs(ring.front().y - ring.back().y) <= epsilon) {
            ring.back().y = ring.front().y;
        }
    }
    Detail::Section section;
    if (Detail::PrepareLoops(region.outer_, region.holes_, region.frame_, section) !=
        BodyStatus::SUCCESS) {
        return {};
    }
    return Detail::RotationalSweep(section, angle);
}

/**
 * @brief Checks a connected control polygon and retains every native rational meridian.
 * @param profile Ordered clamped spatial curves.
 * @param axis Rotation line.
 * @param angle Positive sweep in radians.
 * @return Closed sweep or failure before publication.
 */
Body Revolve(std::span<const Curve> profile, const RotationAxis& axis, double angle) {
    if (profile.empty() || profile.size() > 4096) {
        return {};
    }
    std::vector<Curve> pieces;
    if (std::ranges::any_of(
            profile, [](const Curve& c) { return c.Space().Count() > c.Space().Degree() + 1; })) {
        for (const auto& curve : profile) {
            if (!curve.Space().IsClamped() || curve.Controls().size() > 4096) {
                return {};
            }
            auto spans = curve.BezierPieces();
            if (spans.empty() || pieces.size() + spans.size() > 4096) {
                return {};
            }
            for (auto& span : spans) {
                pieces.push_back(std::move(span));
            }
        }
        profile = pieces;
    }
    if (profile.size() < 2) {
        return {};
    }
    std::vector<Point> controls;
    controls.reserve(2 * profile.size());
    for (const auto& curve : profile) {
        const auto row = curve.Controls();
        if (!curve.Space().IsClamped() || row.size() < 2 || controls.size() + row.size() > 8192) {
            return {};
        }
        for (const auto p : row) {
            if (!(p.w > 0.)) {
                return {};
            }
            controls.push_back(Point(p) / p.w);
        }
    }
    PlaneForm base;
    double    epsilon;
    if (!Placement(axis, controls, base, epsilon)) {
        return {};
    }
    std::vector<glm::dvec2> polygon;
    std::vector<unsigned>   indices;
    polygon.reserve(controls.size() - profile.size());
    indices.reserve(profile.size());
    std::size_t start = 0;
    for (const auto& curve : profile) {
        const auto end = start + curve.Controls().size() - 1;
        if (!(glm::distance(controls[end], controls[(end + 1) % controls.size()]) <= epsilon)) {
            return {};
        }
        indices.push_back(unsigned(polygon.size()));
        for (auto i = start; i < end; ++i) {
            polygon.push_back(Local(base, controls[i], epsilon));
        }
        start = end + 1;
    }
    Detail::Section section;
    for (std::size_t i = 0; i < indices.size(); ++i) {
        const auto j = indices[i], k = indices[(i + 1) % indices.size()];
        if (profile[i].Controls().size() == 2 && std::abs(polygon[j].y - polygon[k].y) <= epsilon) {
            polygon[k].y = polygon[j].y;
        }
    }
    if (Detail::PrepareLoops(polygon, {}, base, section) != BodyStatus::SUCCESS) {
        return {};
    }
    if (section.points_.size() != polygon.size()) {
        return {};
    }
    if (profile.size() == polygon.size()) {
        return Detail::RotationalSweep(section, angle);
    }
    const auto reverse = section.points_[1] != polygon[1];
    section.points_.clear();
    section.next_.clear();
    section.offsets_ = {0, unsigned(profile.size())};
    std::vector<std::optional<Curve>> curves(profile.size());
    for (unsigned i = 0; i < profile.size(); ++i) {
        const auto  index  = reverse ? profile.size() - i - 1 : i;
        const auto  next   = (index + 1) % profile.size();
        const auto& source = profile[index];
        const auto  a = polygon[indices[index]], b = polygon[indices[next]];
        section.points_.push_back(reverse ? b : a);
        section.next_.push_back(unsigned((i + 1) % profile.size()));
        if (source.Controls().size() == 2) {
            continue;
        }
        std::vector<glm::dvec4> row;
        row.reserve(source.Controls().size());
        for (const auto p : source.Controls()) {
            const auto q = Local(base, Point(p) / p.w, epsilon);
            row.emplace_back(q * p.w, 0., p.w);
        }
        row.back() = glm::dvec4(b, 0., 1.) * row.back().w;
        auto curve = Curve::Create(source.Space(), row);
        if (!curve) {
            return {};
        }
        curves[i] = reverse ? curve->ReversedChecked() : std::move(curve);
        if (!curves[i]) {
            return {};
        }
    }
    return Detail::RotationalSweep(section, angle, curves);
}
}
