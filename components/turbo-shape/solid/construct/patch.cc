/**
 * @file patch.cc
 * @brief Builds analytic sheets and rational tensor patches without sampling their outlines.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "patch.h"

#include "solid/nurbs/homogeneous.h"

#include <limits>
#include <numeric>

namespace XOS::TS::Solid {

namespace {
/**
 * @brief Validates a rational boundary space before computing its Greville stations.
 * @param curve One side of the patch.
 * @return Whether the knot space is normalized, clamped and continuous.
 */
bool CanFill(const Curve& curve) {
    const auto& basis = curve.Space();
    const auto  knots = basis.Knots();
    const auto  p     = basis.Degree();
    if (basis.Count() > 2048 || !basis.IsClamped() || knots.front() != 0. || knots[p] != 0. ||
        knots.back() != 1. || knots[basis.Count()] != 1.) {
        return false;
    }
    for (std::size_t i = 1; i < basis.Count(); ++i) {
        if (knots[i] == knots[i + p]) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Checks a homogeneous point before use in a rational Coons blend.
 * @param h Projective point.
 * @return True for a finite Cartesian projection with a positive normal weight.
 */
bool Positive(const glm::dvec4& h) {
    return h.w > std::numeric_limits<double>::min() && std::isfinite(h.w) &&
           Detail::Finite(glm::dvec3(h) / h.w);
}

/**
 * @brief Checks that two directed boundaries join.
 * @param a Corner owned by the U boundary.
 * @param b Corresponding corner of the V boundary.
 * @return True for coincident Cartesian positions and agreeing homogeneous weights.
 */
bool Joined(const glm::dvec4& a, const glm::dvec4& b) {
    constexpr double kWeightTolerance = 256. * std::numeric_limits<double>::epsilon();
    return glm::distance(glm::dvec3(a) / a.w, glm::dvec3(b) / b.w) <= 1.e-9 &&
           std::abs(a.w - b.w) <= kWeightTolerance * std::max(a.w, b.w);
}

/**
 * @brief Computes a Greville abscissa without allocating a knot subvector.
 * @param basis Unit-domain clamped knot sequence.
 * @param i Control index.
 * @return Native parameter at the average of the inner support knots.
 */
double Station(const Basis& basis, std::size_t i) {
    const auto knots = basis.Knots().subspan(i + 1, basis.Degree());
    return std::accumulate(knots.begin(), knots.end(), 0.) / basis.Degree();
}
}

/**
 * @brief Constructs an exact latitude-longitude sphere.
 * @param radius Positive radius.
 * @param center World center.
 * @return Sphere or invalid surface.
 */
Surface Sphere(double radius, const glm::dvec3& center) {
    return Surface::Axial({.kind_ = AxialKind::SPHERE, .radius_ = radius, .origin_ = center});
}

/**
 * @brief Constructs a ring torus.
 * @param major Distance to the tube center.
 * @param minor Tube radius.
 * @param center World center.
 * @return Torus or invalid surface.
 */
Surface Torus(double major, double minor, const glm::dvec3& center) {
    return Surface::Axial(
        {.kind_ = AxialKind::TORUS, .radius_ = major, .end_radius_ = minor, .origin_ = center});
}

/**
 * @brief Constructs a linear generator at constant radius.
 * @param radius Positive radial distance.
 * @param height Axial distance.
 * @return Uncapped cylinder.
 */
Surface CylinderSide(double radius, double height) {
    return ConeSide(radius, height, radius);
}

/**
 * @brief Constructs a linear generator between circular sections.
 * @param radius Lower radius.
 * @param height Axial distance.
 * @param topRadius Upper radius.
 * @return Cone or frustum side.
 */
Surface ConeSide(double radius, double height, double topRadius) {
    return Surface::Axial(
        {.kind_       = AxialKind::LINEAR,
         .radius_     = radius,
         .end_radius_ = topRadius,
         .height_     = height});
}

/**
 * @brief Lifts unweighted positions to a unit-weight net.
 * @param width U count.
 * @param height V count.
 * @param points Control positions.
 * @return Bezier surface or invalid handle.
 */
Surface Bezier(unsigned width, unsigned height, std::span<const glm::dvec3> points) {
    if (width < 2 || height < 2 || width > 17 || height > 17 || width * height != points.size()) {
        return {};
    }
    Tensor net{
        {*Basis::Uniform(width - 1), *Basis::Uniform(height - 1)},
        {}
    };
    net.controls_.reserve(points.size());
    for (const auto& p : points) {
        net.controls_.emplace_back(p, 1.);
    }
    return Surface::Nurbs(std::move(net));
}

/**
 * @brief Retains the exact U curves in a degree-one V space.
 * @param first Starting section.
 * @param second Ending section.
 * @return Ruled surface for matching spaces.
 */
Surface Ruled(const Curve& first, const Curve& second) {
    if (first.Space() != second.Space()) {
        return {};
    }
    Tensor net{
        {first.Space(), *Basis::Uniform(1)},
        {}
    };
    net.controls_.reserve(first.Controls().size() * 2);
    for (const auto row : {first.Controls(), second.Controls()}) {
        net.controls_.insert(net.controls_.end(), row.begin(), row.end());
    }
    return Surface::Nurbs(std::move(net));
}

/**
 * @brief Translates weighted coordinates without altering the weight.
 * @param profile Original section.
 * @param translation Sweep displacement.
 * @return An exact tensor translation surface.
 */
Surface Extrude(const Curve& profile, const glm::dvec3& translation) {
    if (!Detail::Finite(translation) || translation == glm::dvec3(0.)) {
        return {};
    }
    Tensor net{
        {profile.Space(), *Basis::Uniform(1)},
        {}
    };
    const auto row = profile.Controls();
    net.controls_.reserve(row.size() * 2);
    net.controls_.insert(net.controls_.end(), row.begin(), row.end());
    for (const auto& c : row) {
        net.controls_.push_back(c + glm::dvec4(translation * c.w, 0.));
    }
    return Surface::Nurbs(std::move(net));
}

/**
 * @brief Computes transfinite interpolation in homogeneous coordinates.
 * @param bottom Lower U boundary.
 * @param top Upper U boundary.
 * @param left First V boundary.
 * @param right Last V boundary.
 * @return A positive-weight Coons sheet or failure before publication.
 */
Surface Coons(const Curve& bottom, const Curve& top, const Curve& left, const Curve& right) {
    const auto& u = bottom.Space();
    const auto& v = left.Space();
    if (u != top.Space() || v != right.Space() || !CanFill(bottom) || !CanFill(left) ||
        u.Count() * v.Count() > (1u << 20)) {
        return {};
    }
    const auto b = bottom.Controls(), t = top.Controls(), l = left.Controls(), r = right.Controls();
    for (const auto row : {b, t, l, r}) {
        if (!std::ranges::all_of(row, Positive)) {
            return {};
        }
    }
    if (!Joined(b.front(), l.front()) || !Joined(b.back(), r.front()) ||
        !Joined(t.front(), l.back()) || !Joined(t.back(), r.back())) {
        return {};
    }

    Tensor net{
        {u, v},
        {}
    };
    net.controls_.reserve(u.Count() * v.Count());
    std::vector<double> stations;
    stations.reserve(u.Count());
    for (std::size_t i = 0; i < u.Count(); ++i) {
        stations.push_back(Station(u, i));
    }

    /*
     * Preserve all four rows exactly, with the U rows owning corner joins.
     * Subtract their shared bilinear interpolant once from the interior blend.
     */
    net.controls_.insert(net.controls_.end(), b.begin(), b.end());
    for (std::size_t j = 1; j + 1 < v.Count(); ++j) {
        const double y = Station(v, j);
        net.controls_.push_back(l[j]);
        for (std::size_t i = 1; i + 1 < u.Count(); ++i) {
            const double x = stations[i];
            const auto   corners =
                glm::mix(glm::mix(b.front(), b.back(), x), glm::mix(t.front(), t.back(), x), y);
            const auto h = glm::mix(b[i], t[i], y) + glm::mix(l[j], r[j], x) - corners;
            if (!Positive(h)) {
                return {};
            }
            net.controls_.push_back(h);
        }
        net.controls_.push_back(r[j]);
    }
    net.controls_.insert(net.controls_.end(), t.begin(), t.end());
    return Surface::Nurbs(std::move(net));
}

}
