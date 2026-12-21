/**
 * @file revolved-patch.cc
 * @brief Verifies separable circular control rows and classifies the generating meridian.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "revolved-patch.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point                = glm::dvec3;
constexpr double kRelative = 2e-12;

/**
 * @brief Reads a Cartesian point from a positive homogeneous control.
 * @param p Weighted coordinates.
 * @return Dehomogenized point.
 */
Point Cartesian(glm::dvec4 p) noexcept {
    return Point(p) / p.w;
}

/**
 * @brief Requires a continuous chain of quadratic Bezier spans.
 * @param basis Candidate angular knot vector.
 * @return True when each even control starts or ends a span.
 */
bool Quadratic(const Basis& basis) noexcept {
    if (basis.Degree() != 2 || !basis.IsClamped() || basis.Count() % 2 == 0) {
        return false;
    }
    const auto knots = basis.Knots();
    for (std::size_t i = 3; i < basis.Count(); i += 2) {
        if (knots[i] != knots[i + 1] || knots[i] <= knots[i - 1]) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Confirms tangent intersections and half-angle weights for a circular row.
 * @param at Accessor of homogeneous controls along the row.
 * @param count Number of controls.
 * @param epsilon Spatial resolution.
 * @param arc Receives the recovered center, initial direction, normal and radius.
 * @return Positive sweep in radians or zero for a non-circular or retraced row.
 */
double Circle(const auto& at, std::size_t count, double epsilon, AxialForm& arc) noexcept {
    // Subdivision changes the endpoint weights. A positive projective
    // reparameterization normalizes both ends without changing the arc.
    const auto weight = [&](std::size_t i) {
        const auto a = at(i).w, b = at(i + 1).w, c = at(i + 2).w;
        return a == c ? b / a : (b / std::sqrt(a)) / std::sqrt(c);
    };
    std::size_t start = 0;
    for (std::size_t i = 2; i + 2 < count; i += 2) {
        if (weight(i) < weight(start)) {
            start = i;
        }
    }
    const auto a = Cartesian(at(start)), b = Cartesian(at(start + 1)), c = Cartesian(at(start + 2));
    const auto w = weight(start);
    if (!(w > 0. && w < 1. - kRelative)) {
        return 0.;
    }
    arc.origin_       = b + .5 * ((a - b) + (c - b)) / (1. - w * w);
    arc.z_            = glm::normalize(glm::cross(b - a, c - b));
    const auto radial = Cartesian(at(0)) - arc.origin_;
    arc.radius_       = glm::length(radial);
    if (!(arc.radius_ > epsilon && std::abs(glm::dot(radial, arc.z_)) <= epsilon)) {
        return 0.;
    }
    arc.x_       = radial / arc.radius_;
    double sweep = 0.;
    for (std::size_t i = 0; i + 2 < count; i += 2) {
        const auto p     = Cartesian(at(i)) - arc.origin_;
        const auto q     = Cartesian(at(i + 1)) - arc.origin_;
        const auto r     = Cartesian(at(i + 2)) - arc.origin_;
        const auto f     = weight(i);
        const auto angle = std::atan2(glm::dot(arc.z_, glm::cross(p, r)), glm::dot(p, r));
        if (!(angle > kRelative && angle < std::numbers::pi &&
              std::abs(glm::length(r) - arc.radius_) <= epsilon &&
              std::abs(glm::dot(arc.z_, r)) <= epsilon &&
              std::abs(f - std::cos(.5 * angle)) <= kRelative &&
              glm::length(.5 * (p + r) - f * f * q) <= epsilon)) {
            return 0.;
        }
        sweep += angle;
    }
    constexpr auto kTurn = 2. * std::numbers::pi;
    return sweep <= kTurn + kRelative ? std::min(sweep, kTurn) : 0.;
}

/**
 * @brief Identifies straight and circular profiles in the axial plane.
 * @param result Verified rotation receiving the optional analytic support.
 * @param base Frame at the first meridian point.
 * @param epsilon Spatial resolution.
 */
void Classify(RevolvedPatch& result, AxialForm base, double epsilon) {
    const auto& profile = result.turn_.profile_;
    const auto  row     = profile.Controls();
    const auto  start   = Cartesian(row.front());
    const auto  delta   = Cartesian(row.back()) - start;
    const auto  height  = glm::dot(delta, base.z_);
    result.reversed_    = (height < 0.) == result.turn_.swap_;
    if (std::ranges::all_of(row, [&](auto p) {
            return glm::length(glm::cross(Cartesian(p) - start, delta)) <=
                   epsilon * glm::length(delta);
        })) {
        base.kind_   = AxialKind::LINEAR;
        base.height_ = std::abs(height);
        if (height < 0.) {
            base.z_ = -base.z_;
        }
        const auto dr    = glm::dot(delta, base.x_);
        base.end_radius_ = std::abs(dr) <= epsilon ? base.radius_ : base.radius_ + dr;
        result.analytic_ = base;
        return;
    }
    AxialForm arc;
    if (!Quadratic(profile.Space()) ||
        !Circle([&](std::size_t i) { return row[i]; }, row.size(), epsilon, arc)) {
        return;
    }
    const auto offset = arc.origin_ - base.origin_;
    const auto major  = glm::dot(offset, base.x_);
    if (std::abs(glm::dot(offset, glm::cross(base.z_, base.x_))) > epsilon) {
        return;
    }
    base.origin_ += glm::dot(offset, base.z_) * base.z_;
    if (std::abs(major) <= epsilon) {
        base.kind_   = AxialKind::SPHERE;
        base.radius_ = arc.radius_;
    } else if (major > arc.radius_ + epsilon) {
        base.kind_       = AxialKind::TORUS;
        base.radius_     = major;
        base.end_radius_ = arc.radius_;
        if (glm::dot(start + .5 * delta - arc.origin_, base.x_) < 0.) {
            result.reversed_ = !result.reversed_;
        }
    } else {
        return;
    }
    result.analytic_ = base;
}

/**
 * @brief Factors one tensor direction as a positive single-turn rotation.
 * @param net Its immutable control net.
 * @param angle Candidate angular direction.
 * @param base Receives the frame and radii at the profile ends.
 * @param epsilon Receives the spatial resolution.
 * @return Positive sweep or zero on failure.
 */
double Analyze(const Tensor& net, unsigned angle, AxialForm& base, double& epsilon) noexcept {
    const auto& basis   = net.basis_[angle];
    const auto& section = net.basis_[1 - angle];
    if (!Quadratic(basis) || !section.IsClamped() || !section.Degree()) {
        return 0.;
    }
    const auto at = [&](std::size_t i, std::size_t j) {
        return net.controls_[angle ? i * section.Count() + j : j * basis.Count() + i];
    };
    if (!(at(0, 0).w > 0.)) {
        return 0.;
    }
    const auto start = Cartesian(at(0, 0));
    double     size  = 0.;
    for (const auto p : net.controls_) {
        if (!(p.w > 0.)) {
            return 0.;
        }
        size = std::max(size, glm::length(Cartesian(p) - start));
    }
    epsilon = kRelative * size;
    const auto sweep =
        Circle([&](std::size_t i) { return at(i, 0); }, basis.Count(), epsilon, base);
    if (!sweep || !(std::abs(glm::dot(base.x_, base.z_)) < kRelative)) {
        return 0.;
    }
    const auto height = glm::dot(Cartesian(at(0, section.Count() - 1)) - start, base.z_);
    if (!(std::abs(height) > epsilon)) {
        return 0.;
    }
    double previous = 0., previousRadius = base.radius_;
    base.height_     = std::abs(height);
    const auto knots = section.Knots();
    for (std::size_t j = 1; j < section.Count(); ++j) {
        const auto d          = Cartesian(at(0, j)) - base.origin_;
        const auto z          = glm::dot(d, base.z_);
        const auto r          = glm::dot(d, base.x_);
        const auto advance    = height > 0. ? z - previous : previous - z;
        const bool endTangent = section.Degree() > 1 && (j == 1 || j + 1 == section.Count()) &&
                                std::abs(r - previousRadius) > epsilon && advance >= -epsilon;
        if (!(r > epsilon && (advance > epsilon || endTangent) &&
              glm::length(d - r * base.x_ - z * base.z_) <= epsilon) ||
            (j > section.Degree() && knots[j] == knots[j - section.Degree()])) {
            return 0.;
        }
        previous       = z;
        previousRadius = r;
        for (std::size_t i = 1; i < basis.Count(); ++i) {
            const auto p = at(i, j);
            const auto expected =
                (r / base.radius_) * (Cartesian(at(i, 0)) - base.origin_) + z * base.z_;
            if (!(std::abs(p.w / at(0, j).w - at(i, 0).w / at(0, 0).w) <= kRelative &&
                  glm::length((Cartesian(p) - base.origin_) - expected) <= epsilon)) {
                return 0.;
            }
        }
    }
    base.end_radius_ = previousRadius;
    return sweep;
}

/**
 * @brief Extracts a verified section for a bounded rotation.
 * @param surface Original tensor chart.
 * @param net Native homogeneous controls.
 * @param angle Direction to test.
 * @return Sweep, profile and optional primitive.
 */
std::optional<RevolvedPatch> Recognize(const Surface& surface, const Tensor& net, unsigned angle) {
    AxialForm  base;
    double     epsilon;
    const auto sweep = Analyze(net, angle, base, epsilon);
    if (!sweep) {
        return {};
    }
    auto profile = surface.IsoCurveChecked(angle, net.basis_[angle].Range().x);
    if (!profile) {
        return {};
    }
    RevolvedPatch result{
        {std::move(*profile), base.origin_, base.z_, glm::dmat4(1.), angle == 0},
        sweep, {},
        false
    };
    Classify(result, base, epsilon);
    return result;
}

}

/**
 * @brief Reads cylinder parameters without making a copy of the section curve.
 * @param surface Source chart.
 * @return A constant-radius support when all axial controls agree.
 */
std::optional<AxialForm> Detail::SplineCylinder(const Surface& surface) noexcept {
    const auto* net = std::get_if<Tensor>(surface.Form());
    if (!net) {
        return {};
    }
    for (unsigned angle = 0; angle < 2; ++angle) {
        AxialForm base;
        double    epsilon;
        if (!Analyze(*net, angle, base, epsilon)) {
            continue;
        }
        const auto stride   = angle ? 1u : net->basis_[0].Count();
        bool       constant = true;
        for (std::size_t i = 1; i < net->basis_[1 - angle].Count(); ++i) {
            const auto d = Cartesian(net->controls_[i * stride]) - base.origin_;
            constant &= std::abs(glm::dot(d, base.x_) - base.radius_) <= epsilon;
        }
        if (constant) {
            base.kind_       = AxialKind::LINEAR;
            base.end_radius_ = base.radius_;
            if (glm::dot(Cartesian(net->controls_.back()) - base.origin_, base.z_) < 0.) {
                base.z_ = -base.z_;
            }
            return base;
        }
    }
    return {};
}

/**
 * @brief Reads a circular edge for analytic STEP emission.
 * @param curve Exact bounded spatial edge.
 * @param frame Receives the oriented start frame.
 * @return Circle radius or zero.
 */
double Detail::CircularFrame(const Curve& curve, PlaneForm& frame) noexcept {
    if (!Quadratic(curve.Space())) {
        return 0.;
    }
    const auto row = curve.Controls();
    if (std::ranges::any_of(row, [](auto p) { return !(p.w > 0.); })) {
        return 0.;
    }
    /*
     * The endpoint chord vanishes on a complete turn. Pick a scale from
     * all knots so that a closed circle still receives a roundoff allowance.
     */
    const auto start    = Cartesian(row.front());
    double     diameter = 0.;
    for (std::size_t i = 2; i < row.size(); i += 2) {
        diameter = std::max(diameter, glm::distance(start, Cartesian(row[i])));
    }
    const auto epsilon = kRelative * diameter;
    AxialForm  arc;
    if (!Circle([&](std::size_t i) { return row[i]; }, row.size(), epsilon, arc)) {
        return 0.;
    }
    frame = {arc.origin_, arc.x_, glm::cross(arc.z_, arc.x_)};
    return arc.radius_;
}

/**
 * @brief Tries both angular directions without changing native coordinates.
 * @param surface Source tensor chart.
 * @return Recognized revolution if either direction is certified.
 */
std::optional<RevolvedPatch> RecognizeRevolution(const Surface& surface) {
    if (const auto* net = std::get_if<Tensor>(surface.Form())) {
        if (auto u = Recognize(surface, *net, 0)) {
            return u;
        }
        return Recognize(surface, *net, 1);
    }
    return {};
}

}
