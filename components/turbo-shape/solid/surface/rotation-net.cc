/**
 * @file rotation-net.cc
 * @brief Creates finite rotational supports from rational generator poles.
 * @details Adapted from NVIDIA SMLib SmBSplineSurface and NL_CrvCommon. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "surface.h"
#include "solid/affine/orthogonal.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Vector = glm::dvec3;

/**
 * @brief Intersects successive unbounded tangents using the original two-line normal equations.
 * @param a First point on the circle.
 * @param u First tangent.
 * @param b Second point on the circle.
 * @param v Second tangent.
 * @return Average of both closest points, or the chord midpoint for parallel tangents.
 */
Vector TangentPole(Vector a, Vector u, Vector b, Vector v) noexcept {
    u *= 1. / glm::length(u);
    v *= 1. / glm::length(v);
    const auto uu = glm::dot(u, u), uv = glm::dot(u, v), vv = glm::dot(v, v);
    const auto det = uu * vv - uv * uv;
    if (std::abs(det) < 1.e-12) {
        return .5 * a + .5 * b;
    }
    const auto x = glm::dot(u, b - a), y = glm::dot(v, b - a);
    const auto first  = (x * vv - y * uv) / det;
    const auto second = (x * uv - y * uu) / det;
    return .5 * (a + first * u) + .5 * (b + second * v);
}

/**
 * @brief Holds one sweep's angular samples, shared across all circular control rows.
 */
struct CircularRows {
    /**
     * @brief Full span count, half-angle weight and exact closure flag.
     */
    unsigned count_;
    double   weight_;
    bool     close_;
    /**
     * @brief Cosine and sine at the successive span ends.
     */
    std::array<glm::dvec2, 4> directions_;

    /**
     * @brief Applies N_CrvGetConicData's angular cuts before computing the rational weights.
     * @param degrees Positive sweep angle up to one complete turn.
     */
    explicit CircularRows(double degrees) noexcept {
        if (degrees < 1.e-6 || degrees > 360. - 1.e-6) {
            degrees = 360.;
        }
        count_ =
            1u + unsigned(degrees >= 91.) + unsigned(degrees >= 181.) + unsigned(degrees >= 271.);
        close_            = degrees > 360. - .01;
        const double step = std::numbers::pi * (degrees / count_);
        weight_           = std::cos(step / 360.);
        double angle      = 0.;
        for (unsigned i = 0; i < count_; ++i) {
            angle += step / 180.;
            directions_[i] = {std::cos(angle), std::sin(angle)};
        }
    }

    /**
     * @brief Creates the clamped quadratic knot vector shared by all rows.
     * @return Basis with a double knot at each span junction.
     */
    Basis Space() const {
        const auto             end = 2 * count_ + 1;
        std::array<double, 12> knots{};
        for (unsigned i = 1; i < count_; ++i) {
            knots[2 * i + 1] = knots[2 * i + 2] = double(i) / count_;
        }
        knots[end] = knots[end + 1] = knots[end + 2] = 1.;
        return *Basis::Create(2, std::span(knots).first(end + 3));
    }
};
}

/**
 * @brief Sweeps each Euclidean profile pole into a weighted circular row.
 * @param profile Original positive-weight spline, read for the duration of the call.
 * @param origin Axis base.
 * @param axis Positive rotation direction.
 * @param degrees Angular extent in degrees from zero, excluding zero.
 * @param swap True for the meridian in U.
 * @return Checked rational support, or an empty handle on failure or cancellation.
 */
Surface
Surface::RevolveNurbs(const Curve& profile, Vector origin, Vector axis, double degrees, bool swap) {
    if (!(degrees > 0. && degrees <= 360.) || !Detail::Finite(origin) || !Detail::Unitize(axis) ||
        WorkScope::Cancelled()) {
        return {};
    }
    const CircularRows rows(degrees);
    const auto         width = 2 * rows.count_ + 1;
    const auto         poles = profile.Controls();
    Tensor             net{
                    {rows.Space(), profile.Space()},
                    {}
    };
    if (swap) {
        std::swap(net.basis_[0], net.basis_[1]);
    }
    /*
     * CreateCanonical discards the weights of the entire tensor when all
     * products round to one within SM_EFF_ZERO, even for a very short arc.
     */
    const bool rational = std::ranges::any_of(poles, [&](const auto& pole) {
        return std::abs(pole.w - 1.) > 1.e-12 || std::abs(rows.weight_ * pole.w - 1.) > 1.e-12;
    });
    net.controls_.resize(width * poles.size());
    bool active = false;
    for (std::size_t j = 0; j < poles.size(); ++j) {
        if ((j % 64 == 0 && WorkScope::Cancelled()) || !(poles[j].w > 0.)) {
            return {};
        }
        const auto   w      = poles[j].w;
        const auto   p      = Vector(poles[j]) * (1. / w);
        const auto   center = origin + glm::dot(p - origin, axis) * axis;
        const auto   radius = glm::distance(p, center);
        const double zero = 1.e-12 * (1. + std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)}));
        const auto   put  = [&](unsigned i, Vector q) {
            const double weight = rational ? (i % 2 ? rows.weight_ * w : w) : 1.;
            net.controls_[swap ? i * poles.size() + j : j * width + i] =
                glm::dvec4(q * weight, weight);
        };
        if (radius < zero) {
            for (unsigned i = 0; i < width; ++i) {
                put(i, p);
            }
            continue;
        }
        active   = true;
        Vector x = (p - center) / radius, y = glm::cross(axis, x);
        if (!Detail::Unitize(y)) {
            return {};
        }
        if (std::abs(glm::dot(x, y)) > 1.e-12) {
            Vector z;
            if (!Detail::OrthogonalFrame(x, y, z)) {
                return {};
            }
        }
        x *= 1. / glm::length(x);
        y *= 1. / glm::length(y);
        const auto first = center + radius * x + (radius * 0.) * y;
        auto       a     = first;
        auto       u     = -0. * x + y;
        put(0, first);
        for (unsigned i = 0; i < rows.count_; ++i) {
            const auto q    = rows.directions_[i];
            const auto b    = center + (radius * q.x) * x + (radius * q.y) * y;
            const auto v    = -q.y * x + q.x * y;
            const auto pole = TangentPole(a, u, b, v);
            /*
             * The circle is stored in homogeneous coordinates, read back as a
             * Euclidean polygon and then weighted again with the profile weight.
             */
            put(2 * i + 1, (pole * rows.weight_) / rows.weight_);
            put(2 * i + 2, rows.close_ && i + 1 == rows.count_ ? first : b);
            a = b;
            u = v;
        }
    }
    if (!active || WorkScope::Cancelled()) {
        return {};
    }
    return Nurbs(std::move(net));
}

}
