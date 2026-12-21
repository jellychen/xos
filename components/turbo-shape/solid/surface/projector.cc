/**
 * @file projector.cc
 * @brief Implements bounded multistart projection with damped Gauss-Newton iterations.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "projector.h"

#include "solid/nurbs/homogeneous.h"

#include <limits>
#include <numbers>

namespace XOS::TS::Solid {

namespace {
/**
 * @brief Global seed budget and maximum number of nearest seeds used per query.
 */
constexpr std::size_t kGridBudget = 1u << 14;
constexpr std::size_t kCandidates = 32;

/**
 * @brief Chooses the positive representative of an angular coordinate.
 * @param y Signed ordinate.
 * @param x Signed abscissa.
 * @return Angle in radians starting at the zero meridian.
 */
double Angle(double y, double x) noexcept {
    const auto t = std::atan2(y, x);
    return t < 0. ? t + 2. * std::numbers::pi : t;
}

/**
 * @brief Projects onto the meridian in the half-plane containing the query.
 * @param form Analytic axial support with a unit frame.
 * @param point Target in world coordinates.
 * @param hint Fallback meridian on the rotation axis.
 * @return Native longitude and the closest height, latitude or tube angle.
 */
glm::dvec2 AxialProjection(
    const AxialForm&          form,
    const glm::dvec3&         point,
    std::optional<glm::dvec2> hint) noexcept {
    const auto d      = point - form.origin_;
    const auto x      = glm::dot(d, form.x_);
    const auto y      = glm::dot(d, glm::cross(form.z_, form.x_));
    const auto z      = glm::dot(d, form.z_);
    const auto u      = x == 0. && y == 0. ? (hint ? hint->x : 0.) : Angle(y, x);
    const auto radius = std::hypot(x, y);
    if (form.kind_ == AxialKind::SPHERE) {
        return {u, std::atan2(z, radius)};
    }
    if (form.kind_ == AxialKind::TORUS) {
        return {u, Angle(z, radius - form.radius_)};
    }
    const auto delta = form.end_radius_ - form.radius_;
    if (delta == 0.) {
        return {u, std::clamp(z, 0., form.height_)};
    }
    const auto length = std::hypot(delta, form.height_);
    const auto along  = (radius - form.radius_) * (delta / length) + z * (form.height_ / length);
    return {u, form.height_ * std::clamp(along / length, 0., 1.)};
}

/**
 * @brief Builds a knot-aware set of parameters, retaining both endpoints.
 * @param surface Valid bounded surface.
 * @param d Coordinate direction.
 * @return Sorted unique stations for one grid axis.
 */
std::vector<double> Stations(const Surface& surface, int d) {
    const auto          range = *surface.Domain().range_[d];
    std::vector<double> out;
    for (int k = 0; k <= 16; ++k) {
        out.push_back(range.x + (range.y - range.x) * k / 16.);
    }
    std::span<const double> knots;
    if (const auto* net = std::get_if<Tensor>(surface.Form())) {
        knots = net->basis_[d].Knots();
    } else if (const auto* turn = std::get_if<Revolution>(surface.Form());
               turn && d == int(turn->swap_)) {
        knots = turn->profile_.Space().Knots();
    }
    double a = range.x;
    for (double b : knots) {
        if (b <= a || b > range.y) {
            continue;
        }
        out.insert(out.end(), {a, a + (b - a) * .25, a + (b - a) * .75});
        a = b;
        if (out.size() >= 17 + 3 * kGridBudget) {
            break;
        }
    }
    std::ranges::sort(out);
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

/**
 * @brief Refines one candidate, rejecting steps that increase the residual.
 * @param surface Immutable shape.
 * @param target Requested position.
 * @param seed Initial parameters.
 * @param tolerance Maximum accepted error.
 * @return Parameters passing the final distance check.
 */
std::optional<glm::dvec2> Refine(
    const Surface&    surface,
    const glm::dvec3& target,
    glm::dvec2        seed,
    double            tolerance) noexcept {
    const auto& domain  = surface.Domain();
    auto        uv      = domain.Clamp(seed);
    auto        current = surface.Jet(uv.x, uv.y, 1);
    if (!current) {
        return {};
    }
    double distance = glm::distance(target, current->point_), lambda = 1.e-6;
    for (int k = 0; k < 60 && distance > 0.; ++k) {
        const auto&  a  = current->du_;
        const auto&  b  = current->dv_;
        const double aa = glm::dot(a, a), ab = glm::dot(a, b), bb = glm::dot(b, b);
        const double scale = aa + bb;
        const double x = aa + lambda * scale, z = bb + lambda * scale, det = x * z - ab * ab;
        if (!(det > 0.) || !std::isfinite(det)) {
            break;
        }
        const auto   residual = target - current->point_;
        const double f = glm::dot(a, residual), g = glm::dot(b, residual);
        const auto   next  = domain.Clamp(uv + glm::dvec2(z * f - ab * g, x * g - ab * f) / det);
        auto         trial = surface.Jet(next.x, next.y, 1);
        if (!trial) {
            break;
        }
        const double error = glm::distance(trial->point_, target);
        if (error <= distance) {
            const double moved = std::abs(next.x - uv.x) + std::abs(next.y - uv.y);
            uv                 = next;
            current            = trial;
            distance           = error;
            lambda             = std::max(lambda * .1, 1.e-12);
            if (moved <= 1.e-15 * (1. + std::abs(uv.x) + std::abs(uv.y))) {
                break;
            }
        } else {
            lambda *= 10.;
            if (lambda > 1.e8) {
                break;
            }
        }
    }
    if (distance <= tolerance) {
        return uv;
    }
    return {};
}
}

/**
 * @brief Thins the longer direction until the product fits the seed budget.
 * @param surface Shape to query.
 */
SurfaceProjector::SurfaceProjector(const Surface& surface) : surface_(surface) {
    if (!surface || std::get_if<AxialForm>(surface.Form()) || !surface.Domain().range_[0] ||
        !surface.Domain().range_[1]) {
        return;
    }
    auto u = Stations(surface, 0), v = Stations(surface, 1);
    while (u.size() > kGridBudget / v.size()) {
        auto&       samples = u.size() >= v.size() ? u : v;
        const auto  end     = samples.back();
        std::size_t count   = 0;
        for (std::size_t i = 0; i < samples.size(); i += 2) {
            samples[count++] = samples[i];
        }
        samples.resize(count);
        if (samples.back() != end) {
            samples.push_back(end);
        }
    }
    starts_.reserve(u.size() * v.size());
    for (double x : u) {
        for (double y : v) {
            if (const auto p = surface.Point(x, y)) {
                starts_.emplace_back(glm::dvec2{x, y}, *p);
            }
        }
    }
}

/**
 * @brief Uses closed forms on planes and axial surfaces, with bounded searches on other charts.
 * @param point Target in world space.
 * @param tolerance Maximum accepted distance.
 * @param hint Initial parameter pair, if known.
 * @return Accepted native coordinates or failure.
 */
std::optional<glm::dvec2> SurfaceProjector::Project(
    const glm::dvec3&         point,
    double                    tolerance,
    std::optional<glm::dvec2> hint) const noexcept {
    if (!surface_ || !Detail::Finite(point) || !(tolerance >= 0.) || !std::isfinite(tolerance)) {
        return {};
    }
    if (const auto* plane = std::get_if<PlaneForm>(surface_.Form())) {
        const auto   x = plane->du_, y = plane->dv_, delta = point - plane->origin_;
        const auto   n     = glm::cross(x, y);
        const double scale = glm::dot(n, n);
        if (!(scale > 0.)) {
            return {};
        }
        const auto uv =
            glm::dvec2(glm::dot(glm::cross(delta, y), n), glm::dot(glm::cross(x, delta), n)) /
            scale;
        const auto p = surface_.Point(uv.x, uv.y);
        if (p && glm::distance(*p, point) <= tolerance) {
            return uv;
        }
        return {};
    }
    if (const auto* axial = std::get_if<AxialForm>(surface_.Form())) {
        const auto uv = AxialProjection(*axial, point, hint);
        const auto p  = surface_.Point(uv.x, uv.y);
        if (p && glm::distance(*p, point) <= tolerance) {
            return uv;
        }
        return {};
    }
    if (hint) {
        if (auto uv = Refine(surface_, point, *hint, tolerance)) {
            return uv;
        }
    }

    /*
     * The index breaks distance ties in grid order. Keeping only 32 entries
     * avoids a dynamically allocated distance list for every query.
     */
    std::array<std::pair<double, std::size_t>, kCandidates> nearest;
    auto                                                    end = nearest.begin();
    for (std::size_t i = 0; i < starts_.size(); ++i) {
        const auto delta = starts_[i].second - point;
        const auto entry = std::pair{glm::dot(delta, delta), i};
        if (end == nearest.end()) {
            if (entry >= nearest.front()) {
                continue;
            }
            std::pop_heap(nearest.begin(), end--);
        }
        *end++ = entry;
        std::push_heap(nearest.begin(), end);
    }
    std::sort_heap(nearest.begin(), end);
    for (auto it = nearest.begin(); it != end; ++it) {
        if (auto uv = Refine(surface_, point, starts_[it->second].first, tolerance)) {
            return uv;
        }
    }
    return {};
}

}
