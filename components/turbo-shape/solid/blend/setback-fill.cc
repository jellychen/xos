/**
 * @file setback-fill.cc
 * @brief Builds the radial curves, tangent fields and the six setback sectors.
 * @details Adapted from SMLib SmTangentField, N_FillNSidedHole,
 * N_CreateCrossBoundaryDerivCrv and N_CreateCoonsBoundaryCrvs. See solid/NOTICE.
 */

#include "setback-fill.h"

#include "setback-coons.h"
#include "setback-fit.h"

#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;
using Jet   = std::array<Point, 2>;
using Cubic = std::array<Point, 4>;

/**
 * @brief Checks directions before normalization or division by their squared lengths.
 * @param vector Candidate direction.
 * @return True for a finite nonzero direction.
 */
bool Usable(Point vector) {
    const double square = glm::dot(vector, vector);
    return square > 1.e-26 && std::isfinite(square);
}

/**
 * @brief Calculates a radial cubic from its inward direction and the central tangent plane.
 * @param start Midpoint of one side.
 * @param end Common centre.
 * @param direction Unit inward tangent.
 * @param normal Central plane normal.
 * @return Four Bezier points or no value when the end tangent is undefined.
 */
std::optional<Cubic> Spoke(Point start, Point end, Point direction, Point normal) {
    const auto chord      = end - start;
    const auto projection = chord - glm::dot(chord, normal) * normal;
    if (!Usable(projection)) {
        return {};
    }
    const auto   tangent = glm::normalize(projection);
    const auto   sum     = direction + tangent;
    const double a       = 16. - glm::dot(sum, sum);
    const double b       = 12. * glm::dot(sum, chord);
    const double c       = -36. * glm::dot(chord, chord);
    const double arm     = (std::sqrt(b * b - 4. * a * c) - b) / (6. * a);
    return Cubic{start, start + arm * direction, end - arm * tangent, end};
}

/**
 * @brief Evaluates one radial cubic including the derivatives used by both adjacent patches.
 * @param p Four Bezier points.
 * @param t Native unit parameter.
 * @return Position, first derivative and second derivative.
 */
std::array<Point, 3> Radial(const Cubic& p, double t) {
    const auto a = glm::mix(p[0], p[1], t);
    const auto b = glm::mix(p[1], p[2], t);
    const auto c = glm::mix(p[2], p[3], t);
    const auto d = glm::mix(a, b, t), e = glm::mix(b, c, t);
    return {glm::mix(d, e, t), 3. * (e - d), 6. * (c - b - b + a)};
}

/**
 * @brief Evaluates the transverse derivative along a radial cubic.
 * @details Resolve each endpoint derivative in the tangent and perpendicular frame.
 * The two coefficients and the perpendicular basis vector vary linearly.
 * @param p Radial cubic.
 * @param normal Normals at the midpoint and centre.
 * @param across Prescribed transverse derivatives at these ends.
 * @param t Unit parameter.
 * @return Cross derivative and its parameter derivative.
 */
Jet CrossField(const Cubic& p, const Jet& normal, const Jet& across, double t) {
    const auto   d0 = 3. * (p[1] - p[0]), d1 = 3. * (p[3] - p[2]);
    const auto   h0 = glm::normalize(glm::cross(normal[0], d0));
    const auto   h1 = glm::normalize(glm::cross(normal[1], d1));
    const double a  = glm::dot(across[0], d0) / glm::dot(d0, d0);
    const double b  = glm::dot(across[1], d1) / glm::dot(d1, d1);
    const double c = glm::dot(across[0], h0), d = glm::dot(across[1], h1);
    const auto   radial = Radial(p, t);
    const auto   h      = glm::mix(h0, h1, t);
    return {
        glm::mix(a, b, t) * radial[1] + glm::mix(c, d, t) * h,
        (b - a) * radial[1] + glm::mix(a, b, t) * radial[2] + (d - c) * h +
            glm::mix(c, d, t) * (h1 - h0)};
}

/**
 * @brief Extracts one oriented half and normalizes its inherited knots.
 * @param input Whole curve with unit parameter range.
 * @param reverse Whether to run from the other end towards the midpoint.
 * @return A clamped half-curve, or no value if restriction fails.
 */
std::optional<Curve> Half(const Curve& input, bool reverse) {
    auto part = input.Segment(reverse ? .5 : 0., reverse ? 1. : .5);
    if (!part) {
        return {};
    }
    if (reverse) {
        part = part->ReversedChecked();
        if (!part) {
            return {};
        }
    }
    const auto&         basis = part->Space();
    const auto          range = basis.Range();
    std::vector<double> knots;
    knots.reserve(basis.Knots().size());
    for (auto t : basis.Knots()) {
        knots.push_back((t - range.x) / (range.y - range.x));
    }
    auto normalized = Basis::Adopt(basis.Degree(), std::move(knots));
    return normalized ? Curve::Create(*normalized, part->Controls()) : std::nullopt;
}

/**
 * @brief Keeps the fitted outer curve and projected vector field on their original spans.
 * @param fit Full boundary and transverse field.
 * @param reverse Select the second half in reverse order.
 * @param lengths Desired cross derivatives at the vertex and the midpoint.
 * @return Unscaled half and its linear amplitude coefficients, or no value on failure.
 */
std::optional<SetbackSide> Outer(const SetbackFit& fit, bool reverse, glm::dvec2 lengths) {
    auto position = Half(fit.curve_, reverse);
    auto field    = Half(fit.field_, reverse);
    if (!position || !field) {
        return {};
    }
    const Point start(field->Controls().front()), end(field->Controls().back());
    if (!Usable(start) || !Usable(end)) {
        return {};
    }
    const auto scale = lengths / glm::dvec2(glm::length(start), glm::length(end));
    return SetbackSide{std::move(*position), std::move(*field), scale};
}

/**
 * @brief Builds the cubic spoke and its cross-boundary derivative in Bernstein form.
 * @param p Cubic controls.
 * @param normals Normals on the wall and central plane.
 * @param across Cross derivatives in normalized parameters.
 * @param halfDomain Length before the outer curve's parameter normalization.
 * @return Spoke and derivative data, or no value on a singular frame.
 */
std::optional<SetbackSide>
Inner(const Cubic& p, const Jet& normals, const Jet& across, double halfDomain) {
    const Jet  original{across[0] / halfDomain, across[1]};
    const auto a = CrossField(p, normals, original, 0.), b = CrossField(p, normals, original, 1.);
    const auto basis = Basis::Uniform(3).value();
    using Pole       = glm::dvec4;
    auto position    = Curve::Create(
        basis, std::array{Pole(p[0], 1.), Pole(p[1], 1.), Pole(p[2], 1.), Pole(p[3], 1.)});
    auto field = Curve::Create(
        basis,
        std::array{
            Pole(original[0], 1.),
            Pole(a[0] + a[1] / 3., 1.),
            Pole(b[0] - b[1] / 3., 1.),
            Pole(original[1], 1.)});
    if (!position || !field) {
        return {};
    }
    return SetbackSide{
        std::move(*position), std::move(*field), {halfDomain, 1.}
    };
}
}

/**
 * @brief Uses six projected tangent fields to determine a common plane and radial curves.
 * @param ring Whole positively ordered boundary curves.
 * @param axes Inward edge directions at the original vertex.
 * @return The six compatible patches or no value on failure.
 */
std::optional<std::array<Surface, 6>> SetbackFill(
    std::span<const Curve, 6>   ring,
    const std::array<Point, 3>& axes) {
    std::vector<SetbackFit> fits;
    fits.reserve(6);
    std::array<Point, 6>  mid, direction, tangent, normals;
    std::array<double, 6> lengths, halfDomain;
    const bool            reverse = glm::dot(axes[0], glm::cross(axes[1], axes[2])) < 0.;
    for (unsigned i = 0; i < 6; ++i) {
        const auto a = axes[i / 2], b = axes[(i / 2 + 1) % 3], c = axes[(i / 2 + 2) % 3];
        const auto section = i % 2 == 0;
        auto       fit     = FitSetback(
            ring[i], -.5 * (a + (section ? c : b)), -.5 * (a + b), section ? a : Point{}, reverse);
        if (!fit) {
            return {};
        }
        const auto m = fit->curve_.Jet(.5, 1);
        const auto d = fit->field_.Point(.5);
        if (!m || !d || !Usable((*m)[1]) || !Usable(*d)) {
            return {};
        }
        lengths[i]    = fit->length_;
        halfDomain[i] = .5 * fit->domain_;
        mid[i]        = (*m)[0];
        tangent[i]    = .5 * (*m)[1];
        direction[i]  = glm::normalize(*d);
        fits.push_back(std::move(*fit));
    }
    Point centre{}, normal{};
    for (unsigned i = 0; i < 6; ++i) {
        centre += mid[i] + .125 * (lengths[(i + 5) % 6] + lengths[(i + 1) % 6]) * direction[i];
    }
    centre /= 6.;
    for (unsigned i = 0; i < 6; ++i) {
        normal += glm::cross(mid[i] - centre, mid[(i + 1) % 6] - centre);
    }
    if (!Usable(normal)) {
        return {};
    }
    normal = glm::normalize(normal);
    std::array<Cubic, 6>  spokes;
    std::array<Point, 6>  ends;
    std::array<double, 6> speed;
    for (unsigned i = 0; i < 6; ++i) {
        auto       spoke = Spoke(mid[i], centre, direction[i], normal);
        const auto n     = glm::cross(tangent[i], direction[i]);
        if (!spoke || !Usable(n)) {
            return {};
        }
        spokes[i]  = *spoke;
        ends[i]    = 3. * (centre - (*spoke)[2]);
        speed[i]   = 3. * glm::length((*spoke)[1] - mid[i]);
        normals[i] = glm::normalize(n);
    }

    std::vector<SetbackSector> sectors;
    sectors.reserve(6);
    for (unsigned i = 0; i < 6; ++i) {
        const auto prev = (i + 5) % 6;
        const auto u    = fits[i].curve_.Jet(0., 1);
        const auto v    = fits[prev].curve_.Jet(1., 1);
        if (!u || !v) {
            return {};
        }
        const auto du     = .5 * glm::length((*u)[1]);
        const auto dv     = .5 * glm::length((*v)[1]);
        auto       bottom = Outer(fits[i], false, {dv, speed[i]});
        auto       left   = Outer(fits[prev], true, {du, speed[prev]});
        auto       right =
            Inner(spokes[i], {normals[i], normal}, {tangent[i], ends[prev]}, halfDomain[i]);
        auto top = Inner(
            spokes[prev], {normals[prev], normal}, {-tangent[prev], ends[i]}, halfDomain[prev]);
        if (!bottom || !left || !right || !top) {
            return {};
        }
        sectors.push_back(
            {std::move(*bottom), std::move(*left), std::move(*right), std::move(*top)});
    }
    return CloseSetback(std::span<SetbackSector, 6>(sectors), ring);
}

}
