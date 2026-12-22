/**
 * @file wire-fields.cc
 * @brief Constructs the oriented sweep strips of a spatial cutting wire.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "side-field.h"
#include "wire.h"

#include "solid/affine/orthogonal.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Point = glm::dvec3;
using Pole  = glm::dvec4;

/**
 * @brief Normalizes after scaling by the largest component to protect extreme coordinates.
 * @param vector Finite direction, replaced by its unit vector.
 * @return Original length or zero on failure.
 */
double Direction(Point& vector) noexcept {
    const double scale = std::max({std::abs(vector.x), std::abs(vector.y), std::abs(vector.z)});
    if (!(scale > 0. && std::isfinite(scale))) {
        return 0.;
    }
    vector /= scale;
    const auto length = scale * glm::length(vector);
    return Unitize(vector) ? length : 0.;
}

/**
 * @brief Constructs the strips of one wire with a shared target enclosure.
 */
struct WireSweep {
    /**
     * @brief Unit sweep direction and expanded world bounds.
     */
    Point axis_, low_, high_;

    /**
     * @brief Extends a path end across the box, accounting for a steep tangent.
     * @param span First or last span.
     * @param end Select the last endpoint.
     * @param far Positive transverse reach.
     * @return Extended endpoint or no value for a tangent along the sweep.
     */
    std::optional<Point> Extend(const PlacedSegment& span, bool end, double far) const noexcept {
        auto tangent = WireTangent(span, end);
        if (!tangent || !Unitize(*tangent)) {
            return {};
        }
        auto direction = axis_;
        if (!Unitize(direction)) {
            return {};
        }
        const double across = glm::length(glm::cross(*tangent, direction));
        if (!(across > 1.e-9) || !Unitize(*tangent)) {
            return {};
        }
        const auto p = WireEnd(span, end) + *tangent * ((end ? far : -far) / across);
        return Finite(p) ? std::optional(p) : std::nullopt;
    }

    /**
     * @brief Projects a line perpendicular to the sweep before measuring strip width.
     * @param field Ordered destination.
     * @param a Start of the line.
     * @param b End of the line.
     * @return False for a singular or collapsed line.
     */
    bool Line(SideField& field, Point a, Point b) const {
        auto         tangent = b - a;
        const double whole   = Direction(tangent);
        if (!(whole > 0. && std::isfinite(whole) &&
              glm::length(glm::cross(tangent, axis_)) > 1.e-9)) {
            return false;
        }
        auto v = tangent - axis_ * glm::dot(tangent, axis_);
        if (!(Direction(v) > 0.)) {
            return false;
        }
        const auto width = glm::dot(b - a, v);
        auto       plane = Surface::Plane({a, axis_, v});
        if (!plane || !(width > 0. && std::isfinite(width))) {
            return false;
        }
        field.patches_.emplace_back(std::move(plane), false, glm::dvec2(0., width));
        return true;
    }

    /**
     * @brief Translates a rational span across every corner of the target enclosure.
     * @param field Ordered destination.
     * @param poles Two to ten homogeneous poles.
     * @return False for a strip without transverse extent or an invalid support.
     */
    bool Bezier(SideField& field, std::span<const Pole> poles) const {
        std::array<Point, 10> points;
        double                size = 0., across = 0.;
        for (std::size_t i = 0; i < poles.size(); ++i) {
            points[i]        = Point(poles[i]) / poles[i].w;
            const auto delta = points[i] - points[0];
            size             = std::max(size, glm::length(delta));
            across           = std::max(across, glm::length(glm::cross(delta, axis_)));
        }
        if (!(across > 1.e-9 * (1. + size))) {
            return false;
        }

        /*
         * Each pole has its own height. Taking only distances to the start
         * plane can leave a portion of a nonplanar wire inside the target.
         */
        double lo = std::numeric_limits<double>::infinity(), hi = -lo;
        for (unsigned k = 0; k < 8; ++k) {
            const Point corner(
                k & 1 ? high_.x : low_.x, k & 2 ? high_.y : low_.y, k & 4 ? high_.z : low_.z);
            for (std::size_t i = 0; i < poles.size(); ++i) {
                const double h = glm::dot(corner - points[i], axis_);
                lo             = std::min(lo, h);
                hi             = std::max(hi, h);
            }
        }
        if (!(lo < hi && std::isfinite(lo) && std::isfinite(hi))) {
            return false;
        }

        /*
         * U is the fast index and runs along the sweep. Transfer each weight
         * unchanged to both rows before constructing the clamped tensor.
         */
        std::array<Pole, 20> controls;
        for (std::size_t i = 0; i < poles.size(); ++i) {
            const auto w        = poles[i].w;
            controls[2 * i]     = Pole((points[i] + axis_ * lo) * w, w);
            controls[2 * i + 1] = Pole((points[i] + axis_ * hi) * w, w);
        }
        auto surface = Surface::Nurbs(
            *Basis::Uniform(1),
            *Basis::Uniform(unsigned(poles.size() - 1)),
            std::span(controls).first(2 * poles.size()));
        if (!surface) {
            return false;
        }
        field.patches_.emplace_back(std::move(surface));
        return true;
    }

    /**
     * @brief Uses a cylindrical strip only for an exactly parallel arc axis.
     * @param field Ordered destination.
     * @param start Initial point at the arc's start angle.
     * @param arc Valid oriented arc.
     * @return True if the entire arc was represented.
     */
    bool Arc(SideField& field, Point start, const SpatialArc& arc) const {
        auto         z = arc.axis_, x = start - arc.center_;
        const double radius = Direction(x), angle = arc.end_ - arc.start_;
        if (!Unitize(z) || !(radius > 0. && std::isfinite(radius))) {
            return false;
        }
        if (glm::cross(z, axis_) == Point(0.)) {
            auto support =
                Surface::Axial({AxialKind::LINEAR, radius, radius, 1., arc.center_, x, z});
            if (!support) {
                return false;
            }
            field.patches_.emplace_back(
                std::move(support), glm::dot(axis_, z) > 0., glm::dvec2(0., angle));
            return true;
        }

        /*
         * A small axis tilt can create an arbitrarily large drift at distance.
         * Translate rational quadratic arc pieces along the actual sweep.
         */
        const auto y = glm::cross(z, x);
        const auto count =
            unsigned(std::max(1., std::ceil(angle / (std::numbers::pi / 2.) - 1.e-9)));
        const double h = angle / (2. * count), weight = std::cos(h);
        const auto   pole = [&](double t, double w) {
            const auto p = arc.center_ + (x * std::cos(t) + y * std::sin(t)) * (radius / w);
            return Pole(p * w, w);
        };
        double t = 0.;
        for (unsigned i = 0; i < count; ++i) {
            const std::array row{pole(t, 1.), pole(t + h, weight), pole(t + 2. * h, 1.)};
            if (!Bezier(field, row)) {
                return false;
            }
            t += 2. * h;
        }
        return true;
    }

    /**
     * @brief Preserves segment order and adds tangent strips only to open curved ends.
     * @param field Prepared output, discarded on failure.
     * @param spans Nonempty checked wire.
     * @return True for a valid field, including loops whose winding is ambiguous.
     */
    bool Build(SideField& field, std::span<const PlacedSegment> spans) const {
        const auto a = WireEnd(spans.front(), false), b = WireEnd(spans.back(), true);
        const bool closed = glm::distance(a, b) <= 1.e-9 * (1. + glm::length(a));
        auto       first = a, last = b;
        field.patches_.reserve(spans.size() + 2);
        field.kind_ = closed ? FieldKind::LOOP : FieldKind::CURVE;
        if (closed) {
            const auto tolerance = std::max(1.e-9, WireLength(spans) * 1.e-3);
            field.ahead_         = WireTurn(WireSamples(spans, tolerance, 8192), axis_);
        } else {
            const auto middle = (low_ + high_) * .5;
            const auto far    = glm::distance(low_, high_) +
                             std::max(glm::distance(a, middle), glm::distance(b, middle));
            const auto before = Extend(spans.front(), false, far),
                       after  = Extend(spans.back(), true, far);
            if (!before || !after) {
                return false;
            }
            first = *before;
            last  = *after;
            if (!std::holds_alternative<SpatialLine>(spans.front()) && !Line(field, first, a)) {
                return false;
            }
        }

        for (const auto& span : spans) {
            if (const auto* line = std::get_if<SpatialLine>(&span)) {
                if (!Line(
                        field,
                        &span == &spans.front() ? first : line->front(),
                        &span == &spans.back() ? last : line->back())) {
                    return false;
                }
            } else if (const auto* arc = std::get_if<SpatialArc>(&span)) {
                if (!Arc(field, WireEnd(span, false), *arc)) {
                    return false;
                }
            } else if (!Bezier(field, std::get<Curve>(span).Controls())) {
                return false;
            }
        }
        return closed || std::holds_alternative<SpatialLine>(spans.back()) || Line(field, b, last);
    }
};

}

/**
 * @brief Bounds the total work before building any projection grids.
 * @param wires One chain per independent cutting field.
 * @param bounds Native body bounds before expansion.
 * @return Complete list of fields or no value on invalid input.
 */
std::optional<std::vector<SideField>> WireFields(
    std::span<const SweptCurve>    wires,
    const std::pair<Point, Point>& bounds) {
    std::size_t remaining = 4096;
    for (const auto& wire : wires) {
        if (wire.segments_.empty() || wire.segments_.size() > remaining) {
            return {};
        }
        remaining -= wire.segments_.size();
    }

    const double           pad = glm::distance(bounds.first, bounds.second) + 1.;
    std::vector<SideField> fields(wires.size());
    for (std::size_t i = 0; i < wires.size(); ++i) {
        const auto wire = CheckedWire(wires[i]);
        if (!wire) {
            return {};
        }
        const WireSweep sweep{wire->along_, bounds.first - pad, bounds.second + pad};
        if (!sweep.Build(fields[i], wire->segments_)) {
            return {};
        }
    }
    return fields;
}

}
