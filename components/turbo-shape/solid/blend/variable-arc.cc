/**
 * @file variable-arc.cc
 * @brief Fits a nonrational arc with four hard endpoint constraints.
 * @details Adapted from SMLib N_ApproxCircArcWithCrvData and N_FitCrvWeightedLstSqKnots. See
 * solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "variable-arc.h"
#include "variable-trace.h"
#include "solid/nurbs/interpolate.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

namespace {

using Point          = glm::dvec3;
constexpr double kPi = std::numbers::pi;

template <std::size_t N, std::size_t M = N>
using Matrix = std::array<std::array<double, M>, N>;

/**
 * @brief Inverts a small positive Gram matrix with the full unpivoted LU order.
 * @param input Matrix before decomposition.
 * @param inverse Destination for independent solves, one per identity column.
 * @return True if every diagonal can be used.
 */
template <std::size_t N>
bool Invert(const Matrix<N>& input, Matrix<N>& inverse) noexcept {
    auto lu = input;
    for (std::size_t i = 0; i < N; ++i) {
        for (auto j = i; j < N; ++j) {
            double sum = 0.;
            for (std::size_t k = 0; k < i; ++k) {
                sum += lu[i][k] * lu[k][j];
            }
            lu[i][j] -= sum;
        }
        if (!(std::abs(lu[i][i]) >= 1.e-9)) {
            return false;
        }
        for (auto j = i + 1; j < N; ++j) {
            double sum = 0.;
            for (std::size_t k = 0; k < i; ++k) {
                sum += lu[j][k] * lu[k][i];
            }
            lu[j][i] = (lu[j][i] - sum) / lu[i][i];
        }
    }

    for (std::size_t column = 0; column < N; ++column) {
        for (std::size_t i = 0; i < N; ++i) {
            double sum = 0.;
            for (std::size_t j = 0; j < i; ++j) {
                sum += lu[i][j] * inverse[j][column];
            }
            inverse[i][column] = double(i == column) - sum;
        }
        for (auto i = N; i-- > 0;) {
            double sum = 0.;
            for (auto j = i + 1; j < N; ++j) {
                sum += lu[i][j] * inverse[j][column];
            }
            inverse[i][column] = (inverse[i][column] - sum) / lu[i][i];
        }
    }
    return true;
}

/**
 * @brief Multiplies a dense matrix by three right hand sides in coordinate order.
 * @param a Row-major coefficient matrix.
 * @param p Right hand sides in XYZ triples.
 * @return Linear combinations in output row order.
 */
template <std::size_t N, std::size_t M>
std::array<Point, N> Apply(const Matrix<N, M>& a, const std::array<Point, M>& p) noexcept {
    std::array<Point, N> out{};
    for (std::size_t i = 0; i < N; ++i) {
        for (std::size_t j = 0; j < M; ++j) {
            out[i] += a[i][j] * p[j];
        }
    }
    return out;
}

/**
 * @brief Shares the cubic basis and both constrained solves for a fixed control count.
 */
template <std::size_t N>
struct ArcSystem {
    /**
     * @brief Cubic knot vector and active spans of the interior sample rows.
     */
    Basis                                    space_;
    std::array<std::size_t, 4 * (N - 1) - 1> offsets_{};
    Matrix<4 * (N - 1) - 1, 4>               weights_{};
    /**
     * @brief Inverse normal matrix, endpoint conditions and multiplier system.
     */
    Matrix<N>    inverse_{};
    Matrix<4, N> constraints_{};
    Matrix<N, 4> influence_{};
    Matrix<4>    coupling_{};
};

/**
 * @brief Factors the geometry-independent equations in native accumulation order.
 * @return Immutable coefficients or no value on a singular solve.
 */
template <std::size_t N>
std::optional<ArcSystem<N>> Prepare() {
    constexpr std::size_t     kSamples = 4 * (N - 1);
    constexpr double          kStep    = 1. / kSamples;
    std::array<double, N + 4> knots{};
    for (std::size_t i = 4; i < N; ++i) {
        knots[i] = (i - 3) * (1. / (N - 3));
    }
    std::fill_n(knots.begin() + N, 4, 1.);
    auto space = Basis::Create(3, knots);
    if (!space) {
        return {};
    }

    ArcSystem<N> system{std::move(*space)};
    Matrix<N>    normal{};
    for (std::size_t sample = 0; sample <= kSamples; ++sample) {
        const auto position = sample == kSamples ? 1. : sample * kStep;
        const auto row      = system.space_.Evaluate(position, 1, false);
        if (!row) {
            return {};
        }
        const auto offset = row->first_;
        if (!sample || sample == kSamples) {
            const auto first = sample == 0 ? 0 : 2;
            for (unsigned k = 0; k < 2; ++k) {
                std::copy_n(
                    row->rows_[k].begin(), 4, system.constraints_[first + k].begin() + offset);
            }
            continue;
        }
        auto& weights               = system.weights_[sample - 1];
        system.offsets_[sample - 1] = offset;
        std::copy_n(row->rows_[0].begin(), 4, weights.begin());
        for (unsigned i = 0; i < 4; ++i) {
            for (unsigned j = 0; j < 4; ++j) {
                normal[offset + i][offset + j] += weights[i] * weights[j];
            }
        }
    }
    if (!Invert(normal, system.inverse_)) {
        return {};
    }
    Matrix<4> gram{};
    for (std::size_t i = 0; i < N; ++i) {
        for (unsigned j = 0; j < 4; ++j) {
            for (std::size_t k = 0; k < N; ++k) {
                system.influence_[i][j] += system.inverse_[i][k] * system.constraints_[j][k];
            }
        }
    }
    for (unsigned i = 0; i < 4; ++i) {
        for (unsigned j = 0; j < 4; ++j) {
            for (std::size_t k = 0; k < N; ++k) {
                gram[i][j] += system.constraints_[i][k] * system.influence_[k][j];
            }
        }
    }
    if (!Invert(gram, system.coupling_)) {
        return {};
    }
    return system;
}

/**
 * @brief Fits uniform angular samples with prescribed positions and derivatives.
 * @param center Arc origin.
 * @param x First radial unit vector.
 * @param y First unit tangent.
 * @param theta Angle in radians.
 * @param radius Positive radius.
 * @return Least-squares cubic or no value if a basis or solve failed.
 */
template <std::size_t N>
std::optional<Curve> Fit(Point center, Point x, Point y, double theta, double radius) {
    constexpr std::size_t kSamples = 4 * (N - 1);
    constexpr double      kStep    = 1. / kSamples;
    static const auto     system   = Prepare<N>();
    if (!system) {
        return {};
    }
    /*
     * sm_ApproxCircArc constructs both endpoints before the NLib fitter
     * renormalizes its copy of the axes for interior samples and tangents.
     */
    const auto endpointX = x, endpointY = y;
    x = glm::normalize(x);
    y = glm::normalize(y);
    std::array<Point, N> right{};
    std::array<Point, 4> ends{};
    for (std::size_t sample = 0; sample <= kSamples; ++sample) {
        const auto position = sample == kSamples ? 1. : sample * kStep;
        const auto s = std::sin(theta * position), c = std::cos(theta * position);
        if (!sample || sample == kSamples) {
            const auto first     = sample == 0 ? 0 : 2;
            const auto magnitude = radius * theta;
            ends[first]          = center + (radius * c) * endpointX + (radius * s) * endpointY;
            ends[first + 1]      = (-magnitude * s) * x + (magnitude * c) * y;
            continue;
        }
        const auto  point   = center + (radius * c) * x + (radius * s) * y;
        const auto  offset  = system->offsets_[sample - 1];
        const auto& weights = system->weights_[sample - 1];
        for (unsigned i = 0; i < 4; ++i) {
            right[offset + i] += weights[i] * point;
        }
    }
    const auto free     = Apply(system->inverse_, right);
    auto       residual = Apply(system->constraints_, free);
    for (unsigned i = 0; i < 4; ++i) {
        residual[i] -= ends[i];
    }
    const auto correction = Apply(system->influence_, Apply(system->coupling_, residual));
    std::vector<glm::dvec4> poles;
    poles.reserve(N);
    for (std::size_t i = 0; i < N; ++i) {
        poles.emplace_back(free[i] - correction[i], 1.);
    }
    poles.front() = {ends[0], 1.};
    poles.back()  = {ends[2], 1.};
    return Curve::Adopt(Basis(system->space_), std::move(poles));
}

/**
 * @brief Normalizes a finite vector using SmVector3d::Unitize's length threshold.
 * @param v Direction to normalize in place.
 * @return False on a zero, overflowing or nonfinite vector.
 */
bool Unit(Point& v) noexcept {
    const auto squared = glm::dot(v, v);
    if (!(squared >= 1.e-24 && std::isfinite(squared))) {
        return false;
    }
    v /= std::sqrt(squared);
    return true;
}

/**
 * @brief Snaps the quadrant in degrees before the tolerance-table lookup.
 * @param degrees Requested sweep.
 * @return Adjusted positive sweep.
 */
double Snap(double degrees) noexcept {
    return std::abs(degrees - 90.) < 1.e-10 ? 90. : degrees;
}

/**
 * @brief Interpolates the high control index before rounding up.
 * @param degrees Adjusted angle in degrees.
 * @param perEdge Select the 0.1 percent row of the approximation table.
 * @return Last control index.
 */
unsigned LastControl(double degrees, bool perEdge) noexcept {
    constexpr std::array<double, 5> kFine{3., 4., 6., 7., 9.}, kCoarse{3., 3., 4., 5., 6.};
    const unsigned                  i = std::min(3u, static_cast<unsigned>(degrees / 45.));
    /*
     * N_SrfFuncEvalPt blends the tolerance rows before the angular spans.
     * N_BasisEval computes each ratio separately. A complement rounded before
     * multiplication can move an integral result across the ceiling.
     */
    constexpr auto lower = .05 - .01, upper = .1 - .05;
    const auto     entry = [&](unsigned j) {
        if (perEdge) {
            return kCoarse[j];
        }
        return (upper / (lower + upper)) * kFine[j] + (lower / (lower + upper)) * kCoarse[j];
    };
    const auto left = degrees - i * 45., right = (i + 1) * 45. - degrees;
    const auto delta = right + left;
    return static_cast<unsigned>(
        std::ceil((right / delta) * entry(i) + (left / delta) * entry(i + 1)));
}

/**
 * @brief Selects the cubic fit from the two bracketing tolerance rows.
 * @param center Center position.
 * @param x Initial direction.
 * @param y Initial tangent.
 * @param angle Sweep in degrees.
 * @param radius Section radius.
 * @param perEdge Use the tolerance of the executive's per-edge generator.
 * @param minimum Common last index of the section family or zero for an independent fit.
 * @return Checked polynomial section.
 */
std::optional<Curve>
Arc(Point center, Point x, Point y, double angle, double radius, bool perEdge, unsigned minimum) {
    if (!(radius > 0. && std::isfinite(radius) && angle > 0. && angle <= 180.)) {
        return {};
    }
    const auto degrees = Snap(angle);
    const auto index   = std::max(LastControl(degrees, perEdge), minimum);
    const auto theta   = degrees * (kPi / 180.);
    x                  = glm::normalize(x);
    y                  = glm::normalize(y);
    switch (index) {
    case 3: {
        const auto       c = std::cos(theta), s = std::sin(theta);
        const auto       magnitude = radius * theta;
        const std::array ends{center + radius * x, center + (radius * c) * x + (radius * s) * y};
        x = glm::normalize(x);
        y = glm::normalize(y);
        return InterpolateWithDerivatives(
            ends,
            magnitude * y,
            (-magnitude * s) * x + (magnitude * c) * y,
            3,
            Parameterization::UNIFORM);
    }
    case 4:  return Fit<5>(center, x, y, theta, radius);
    case 5:  return Fit<6>(center, x, y, theta, radius);
    case 6:  return Fit<7>(center, x, y, theta, radius);
    case 7:  return Fit<8>(center, x, y, theta, radius);
    case 8:  return Fit<9>(center, x, y, theta, radius);
    default: return {};
    }
}

/**
 * @brief Measures the circular sweep and returns the orthogonal plane axis.
 * @param first First radial gap, normalized on success.
 * @param last Second radial gap.
 * @param axis Normal of the oriented section plane.
 * @return Sweep in degrees or zero for a singular section.
 */
double Sweep(Point& first, Point last, Point& axis) noexcept {
    if (!Unit(first) || !Unit(last)) {
        return 0.;
    }
    axis = glm::cross(first, last);
    if (!Unit(axis)) {
        return 0.;
    }
    /*
     * SmVector3d::CCWAngleBetween projects both radii before AngleBetween.
     * Retain the order near quadrants where one ulp can change the control count.
     */
    const auto a  = glm::cross(glm::cross(axis, first), axis);
    const auto b  = glm::cross(glm::cross(axis, last), axis);
    const auto aa = glm::dot(a, a), bb = glm::dot(b, b);
    const auto dot     = glm::dot(a, b);
    const auto squared = dot * dot / aa / bb;
    double     angle;
    if (squared < .81) {
        angle = std::acos(std::copysign(std::sqrt(squared), dot));
    } else {
        const auto cross = glm::cross(a, b);
        angle            = std::asin(std::sqrt(glm::dot(cross, cross) / aa / bb));
        if (dot < 0.) {
            angle = kPi - angle;
        }
    }
    if (!(angle >= 1.e-6 && angle <= kPi - 1.e-6)) {
        return 0.;
    }
    return angle * 180. / kPi;
}

}

bool VariableSections::Include(Point first, Point last) noexcept {
    Point      axis;
    const auto angle = Sweep(first, last, axis);
    if (!angle) {
        return false;
    }
    index_ = std::max(index_, LastControl(Snap(angle), true));
    return true;
}

bool VariableSections::IncludeContacts(std::span<const VariableStation> trace) noexcept {
    if (!index_ || trace.empty()) {
        return false;
    }
    auto family = *this;
    for (const auto& station : trace) {
        const auto first = station.point_.y, other = station.contact_.x;
        const auto radius = station.contact_.y;
        if (!std::isfinite(first) || !std::isfinite(other) || !std::isfinite(radius)) {
            return false;
        }
        if (other == radius || std::sqrt(first * first + other * other) < kVariableApproximation) {
            continue;
        }
        // In support coordinates the center is (first, radius). The two
        // contacts are (first, 0) and (0, other), with a shared axial position.
        const auto gap = other - radius;
        const auto r1 = std::abs(radius), r2 = std::sqrt(first * first + gap * gap);
        if (r1 < 1.e-12 || r2 < 1.e-12) {
            return false;
        }
        if (std::abs(r1 - r2) > r1 / 10.) {
            continue;
        }
        if (!family.Include({0., -radius, 0.}, {-first, gap, 0.})) {
            return false;
        }
    }
    *this = family;
    return true;
}

std::optional<Curve> VariableSections::Contact(Point center, Point first, Point last) const {
    const auto radius = glm::length(first);
    Point      axis;
    const auto angle = Sweep(first, last, axis);
    if (!angle) {
        return {};
    }
    auto y = glm::cross(axis, first);
    auto x = glm::cross(y, axis);
    if (!Unit(x) || !Unit(y)) {
        return {};
    }
    return Arc(center, x, y, angle, radius, true, index_);
}

std::optional<Curve>
VariableSections::Profile(Point center, Point x, Point y, double angle, double radius) const {
    if (!index_) {
        return {};
    }
    return Arc(center, x, y, angle, radius, true, index_);
}

std::optional<Curve>
VariableArc(Point center, Point x, Point y, double angle, double radius, bool perEdge) {
    return Arc(center, x, y, angle, radius, perEdge, 0);
}

}
