/**
 * @file round-trim.cc
 * @brief Rebuilds the circular trim used by planar end faces of revolved solids.
 * @details Adapted from USD BRep SmBSplineSurface, NL_CrvCommon and SmSurface. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "round-trim.h"

#include "contact-face.h"
#include "trim-mirror.h"
#include "solid/affine/orthogonal.h"
#include "solid/curve/curve-values.h"
#include "solid/curve/plane-section.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Ring  = std::array<glm::dvec4, 9>;
using Knots = std::array<double, 12>;

/**
 * @brief Intersects successive unit tangent lines and averages the two evaluated positions.
 * @param p First point on the circle.
 * @param a First unit tangent.
 * @param q Second point on the circle.
 * @param b Second unit tangent.
 * @return Middle pole before weighting.
 */
glm::dvec3 Intersection(glm::dvec3 p, glm::dvec3 a, glm::dvec3 q, glm::dvec3 b) noexcept {
    const auto   delta = q - p;
    const double aa = glm::dot(a, a), ab = glm::dot(a, b), bb = glm::dot(b, b);
    const double da = glm::dot(a, delta), db = glm::dot(b, delta);
    const double det = aa * bb - ab * ab;
    const double u = (da * bb - db * ab) / det, v = (da * ab - db * aa) / det;
    return .5 * (p + u * a) + .5 * (q + v * b);
}

/**
 * @brief Evaluates an endpoint of the scaled generating line before revolving it.
 * @param axis Canonical cone or cylinder.
 * @param top Selects the end of the line.
 * @return Starting pole for the selected parallel.
 */
glm::dvec3 Start(const AxialForm& axis, bool top) noexcept {
    const auto start = axis.origin_ + axis.radius_ * axis.x_;
    if (!top) {
        return start;
    }
    if (axis.radius_ == axis.end_radius_) {
        // The cylinder is created with an unbounded unit-speed line, then trimmed.
        return start + axis.height_ * (axis.z_ / glm::length(axis.z_));
    }
    const auto   line      = axis.height_ * axis.z_ + (axis.end_radius_ - axis.radius_) * axis.x_;
    const double length    = glm::length(line);
    const auto   direction = line / length;
    return start + axis.height_ * (direction / glm::length(direction)) * (length / axis.height_);
}

/**
 * @brief Constructs four rational quadrants from endpoint tangents on a surface of revolution.
 * @param axis Canonical generating line and frame.
 * @param top Selects the upper circle.
 * @param spacing Builds the reference parallel used only to parameterize the sweep.
 * @return Homogeneous poles in positive angular order.
 */
Ring Circle(const AxialForm& axis, bool top, bool spacing) noexcept {
    const auto   first  = Start(axis, top);
    const auto   z      = axis.z_ / glm::length(axis.z_);
    const auto   center = axis.origin_ + glm::dot(first - axis.origin_, z) * z;
    const auto   radial = first - center;
    const double radius = glm::length(radial);
    // The surface grid unitizes Y before the arc builder normalizes both axes.
    // The spacing curve passes its original cross product to the same builder.
    const auto       reference = radial / radius;
    const auto       cross     = glm::cross(z, reference);
    const auto       x         = glm::normalize(reference);
    const auto       y         = glm::normalize(spacing ? cross : cross / glm::length(cross));
    constexpr double step      = std::numbers::pi * 90. / 180.;
    const double     weight    = std::cos(step / 2.);
    Ring             poles;
    glm::dvec3       prev{}, tangent{};
    for (unsigned i = 0; i <= 4; ++i) {
        const double angle = i * step;
        const double c = std::cos(angle), s = std::sin(angle);
        const auto   p = center + (radius * c) * x + (radius * s) * y;
        const auto   t = glm::normalize(-s * x + c * y);
        if (i) {
            const auto mid   = Intersection(prev, tangent, p, t);
            poles[2 * i - 1] = {weight * mid, weight};
        }
        poles[2 * i] = {p, 1.};
        prev         = p;
        tangent      = t;
    }
    poles.back() = poles.front();
    return poles;
}

constexpr Knots kQuarters{0., 0., 0., .25, .25, .5, .5, .75, .75, 1., 1., 1.};

/**
 * @brief Measures a complete circle or a single quadratic quadrant by its osculating samples.
 * @param poles Unit-domain circle before reparameterization.
 * @param first First quadrant of the interval.
 * @param closed Selects all four quadrants without repeating the seam.
 * @return Arc length or no value for a singular sample.
 */
std::optional<double> ArcMeasure(const Ring& poles, unsigned first, bool closed) noexcept {
    const unsigned             count = closed ? 16 : 5;
    std::array<glm::dvec3, 16> points;
    glm::dvec3                 center{}, normal{};
    for (unsigned i = 0; i < count; ++i) {
        // At a double knot the full circle takes the next span. Each extracted
        // quadrant retains its own right endpoint instead.
        const unsigned                        span = 2 + 2 * (first + (closed ? i / 4 : 0));
        std::array<std::array<double, 17>, 3> rows;
        if (!FillKnotRows<true, true>(kQuarters, 2, span, .25 * first + .0625 * i, rows)) {
            return {};
        }
        const auto jet = ReduceCurve<2, glm::dvec3>(rows, poles.data() + span - 2, 2, true);
        if (!jet) {
            return {};
        }
        const auto   velocity = (*jet)[1];
        const auto   binormal = glm::cross(velocity, (*jet)[2]);
        const double speed = glm::length(velocity), area = glm::length(binormal);
        if (!(speed > 0. && area > 0.)) {
            return {};
        }
        const double curvature = area / (speed * speed * speed);
        const auto   axis      = binormal * (1. / area);
        const auto   inward    = glm::cross(axis, velocity * (1. / speed));
        points[i]              = (*jet)[0];
        center += points[i] + (1. / curvature) * inward;
        normal += axis;
    }
    const double factor = 1. / count;
    center *= factor;
    normal *= factor;
    double radius = 0.;
    for (unsigned i = 0; i < count; ++i) {
        radius += glm::length(points[i] - center);
    }
    radius *= factor;
    double degrees = 360.;
    if (!closed) {
        const auto   x      = glm::normalize(points[0] - center);
        const auto   end    = points[4] - center;
        const double cosine = glm::dot(x, end) / (glm::length(x) * glm::length(end));
        degrees             = 180. * (std::acos(std::clamp(cosine, -1., 1.)) / std::numbers::pi);
        if (glm::dot(glm::cross(normal, x), end) < 0.) {
            degrees = 360. - degrees;
        }
    }
    return (degrees / 180.) * std::numbers::pi * radius;
}

/**
 * @brief Replaces repeated angular knots with cumulative arc lengths of the base parallel.
 * @param poles Base circle in homogeneous coordinates.
 * @return Complete knot vector including both tripled end knots.
 */
std::optional<Knots> ArcKnots(const Ring& poles) noexcept {
    const auto length = ArcMeasure(poles, 0, true);
    if (!length) {
        return {};
    }
    Knots  knots{};
    double sum = 0.;
    for (unsigned i = 0; i < 3; ++i) {
        const auto d = ArcMeasure(poles, i, false);
        if (!d) {
            return {};
        }
        sum += *d;
        knots[3 + 2 * i] = knots[4 + 2 * i] = sum;
    }
    knots[9] = knots[10] = knots[11] = *length;
    return knots;
}

/**
 * @brief Builds a plane from the three loop samples and the control polygon extent.
 * @param basis Parameter space of the spatial circle.
 * @param poles Homogeneous circle controls.
 * @return Plane and its padded integration bounds.
 */
std::optional<PlanarChart> Plane(const Basis& basis, const Ring& poles) noexcept {
    const double end = basis.Range().y;
    const auto   b   = CurvePoint<glm::dvec3>(basis, poles, .3 * end, false, true);
    const auto   c   = CurvePoint<glm::dvec3>(basis, poles, .6 * end, false, true);
    if (!b || !c) {
        return {};
    }
    const auto       start = glm::dvec3(poles.front());
    const std::array points{start, *b, *c};
    glm::dvec3       normal{}, base{};
    for (unsigned i = 0; i < 3; ++i) {
        const auto p = points[i], q = points[(i + 1) % 3];
        normal.x += (p.y - q.y) * (p.z + q.z);
        normal.y += (p.z - q.z) * (p.x + q.x);
        normal.z += (p.x - q.x) * (p.y + q.y);
        base += p;
    }
    base /= 3.;
    // Loop orientation, plane fitting and the planar point sequence each
    // normalize the result before construction of the orthonormal frame.
    if (!Unitize(normal) || !Unitize(normal) || !Unitize(normal)) {
        return {};
    }
    auto       z = normal;
    glm::dvec3 x{}, y{};
    if (!OrthogonalFrame(z, x, y)) {
        return {};
    }
    if (glm::dot(normal, glm::cross(x, y)) < 0.) {
        y = -y;
    }
    auto low = start, high = start;
    for (auto h : poles) {
        const auto p = glm::dvec3(h) / h.w;
        low          = glm::min(low, p);
        high         = glm::max(high, p);
    }
    const auto   middle = low + .5 * (high - low);
    const double extent = 1.1 * glm::length(high - middle);
    x *= extent;
    y *= extent;
    const auto       center = middle - glm::dot(middle - base, normal) * normal;
    const auto       origin = center - x - y;
    const auto       u = center + x - y - origin, v = center - x + y - origin;
    const glm::dvec2 scale(glm::length(u), glm::length(v));
    if (!(scale.x > 0. && scale.y > 0.)) {
        return {};
    }
    const auto du = u / scale.x;
    auto       dv = v / scale.y;
    if (std::abs(glm::dot(du, dv)) > 1.e-12) {
        dv = glm::cross(glm::cross(du, dv), du);
        dv /= glm::length(dv);
    }
    return PlanarChart{
        {origin, du, dv},
        scale, low - ZoneTolerance(), high + ZoneTolerance(), 0.
    };
}

/**
 * @brief Checks the angular threshold for arc-length parameterization.
 * @param axis Linear surface of revolution.
 * @return True for generating lines within 0.001 degrees of the rotation axis.
 */
bool Parallel(const AxialForm& axis) noexcept {
    const auto   line      = axis.height_ * axis.z_ + (axis.end_radius_ - axis.radius_) * axis.x_;
    const auto   unit      = line / glm::length(line);
    const auto   direction = unit / glm::length(unit);
    const auto   cross     = glm::cross(direction, axis.z_);
    const double sine      = std::sqrt(
        glm::dot(cross, cross) / glm::dot(direction, direction) / glm::dot(axis.z_, axis.z_));
    return sine < .5 && std::asin(sine) < .001 * (std::numbers::pi / 180.);
}

}

/**
 * @brief Projects the rational circle and mirrors the lower chart after stitching.
 * @param face Prepared planar face on the native shell.
 * @return Oriented chart and its closed UV spline.
 */
std::optional<RoundTrim> RoundTrim::Read(const ContactFace& face) {
    const auto& profile = face.index_.round_;
    if (!profile || profile->inner_ || face.index_.RoundSlot(face.face_) > 1) {
        return {};
    }
    const auto& axis = *profile->outer_;
    const bool  top  = face.face_ != 0;
    if (!(axis.height_ > 0. && axis.radius_ > ZoneTolerance() &&
          axis.end_radius_ > ZoneTolerance())) {
        return {};
    }

    const auto poles = Circle(axis, top, false);
    const auto knots =
        Parallel(axis) ? ArcKnots(Circle(axis, false, true)) : std::optional{kQuarters};
    if (!knots) {
        return {};
    }

    const auto basis = Basis::Create(2, *knots);
    if (!basis) {
        return {};
    }
    auto plane = Plane(*basis, poles);
    if (!plane) {
        return {};
    }

    if (top) {
        // The surviving seam vertex is evaluated on the trimmed generator.
        // Its tolerance grows by the gap to the discarded circle vertex.
        const auto   p      = Start(axis, false);
        const auto   q      = glm::dvec3(poles[0]);
        const auto   delta  = q - p;
        const double length = glm::length(delta);
        if (!(length > 0. && glm::dot(delta, axis.z_) > 0.)) {
            return {};
        }
        const auto   direction = delta / length;
        const double scale     = length / glm::dot(delta, axis.z_);
        const auto   vertex    = p + (glm::dot(q - axis.origin_, axis.z_) * scale) *
                                    (direction / glm::length(direction));
        const double tolerance = ZoneTolerance() + glm::length(vertex - q);
        plane->low_            = glm::min(plane->low_, vertex - tolerance);
        plane->high_           = glm::max(plane->high_, vertex + tolerance);
    }

    auto&                     f = plane->frame_;
    std::array<glm::dvec3, 9> uv;
    for (unsigned i = 0; i < 9; ++i) {
        const auto       h     = poles[i];
        const auto       delta = glm::dvec3(h) * (1. / h.w) - f.origin_;
        const glm::dvec2 coords(glm::dot(delta, f.du_), glm::dot(delta, f.dv_));
        const auto       p  = (coords / plane->scale_) * h.w;
        uv[top ? i : 8 - i] = {top ? p : MirrorTrim(p / h.w) * h.w, h.w};
    }

    auto oriented = *knots;
    if (!top) {
        // Swap the bilinear corner net and recover its analytical axes.
        const auto u  = f.origin_ + f.dv_ * plane->scale_.y - f.origin_;
        const auto v  = f.origin_ + f.du_ * plane->scale_.x - f.origin_;
        plane->scale_ = {glm::length(u), glm::length(v)};
        if (!(plane->scale_.x > 0. && plane->scale_.y > 0.)) {
            return {};
        }
        f.du_ = u / plane->scale_.x;
        f.dv_ = v / plane->scale_.y;
        if (std::abs(glm::dot(f.du_, f.dv_)) > 1.e-12) {
            glm::dvec3 normal;
            if (!OrthogonalFrame(f.du_, f.dv_, normal)) {
                return {};
            }
        }
        for (unsigned i = 3; i < 9; ++i) {
            oriented[i] = knots->back() - (*knots)[11 - i];
        }
    }

    auto spline = UVSpline::Rational(oriented, uv);
    if (!spline) {
        return {};
    }
    return RoundTrim{*plane, std::move(*spline)};
}

}
