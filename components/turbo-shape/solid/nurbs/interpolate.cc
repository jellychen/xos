/**
 * @file interpolate.cc
 * @brief Builds global curve and tensor interpolants using the SMLib band systems.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "interpolate.h"

#include "interpolation-system.h"

#include <utility>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Checks the degree, control count and existing basis storage budget.
 * @param count Number of samples along this axis.
 * @param degree Polynomial degree.
 * @return True when a clamped basis fits.
 */
bool Fits(std::size_t count, unsigned degree) noexcept {
    return degree && degree <= 16 && count > degree && count <= (1u << 18) - degree - 1;
}

/**
 * @brief Forms the clamped knot vector using increasing parameter sums for each average.
 * @param parameters Unit-domain sample coordinates.
 * @param degree Polynomial degree.
 * @return Clamped knot sequence before basis validation.
 */
std::vector<double> AveragedKnots(std::span<const double> parameters, unsigned degree) {
    const auto          count = parameters.size();
    std::vector<double> knots(count + degree + 1, parameters.back());
    std::fill_n(knots.begin(), degree + 1, parameters.front());
    for (std::size_t i = 1; i + degree < count; ++i) {
        double sum = 0.;
        for (unsigned j = 0; j < degree; ++j) {
            sum += parameters[i + j];
        }
        knots[i + degree] = sum / degree;
    }
    return knots;
}

/**
 * @brief Validates a prescribed sequence before indexing the band rows.
 * @param axis Clamped basis and native parameters.
 * @return True for ordered finite samples spanning the basis.
 */
bool ValidAxis(InterpolationAxis axis) noexcept {
    const auto& basis  = axis.basis_;
    const auto  values = axis.parameters_;
    if (values.size() != basis.Count() || !basis.IsClamped() || values.front() != basis.Range().x ||
        values.back() != basis.Range().y) {
        return false;
    }
    for (std::size_t i = 1; i < values.size(); ++i) {
        if (!(values[i] >= values[i - 1])) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Converts Cartesian samples to unit weight and preserves prescribed homogeneous input.
 * @param points Borrowed samples.
 * @return Private storage reused as the final control net.
 */
template <class Point>
std::vector<glm::dvec4> Samples(std::span<const Point> points) {
    if constexpr (Point::length() == 4) {
        return {points.begin(), points.end()};
    } else {
        std::vector<glm::dvec4> net;
        net.reserve(points.size());
        for (const auto& p : points) {
            net.emplace_back(p, 1.);
        }
        return net;
    }
}

/**
 * @brief Solves the specified curve system with the bandwidth of N_FitCrvInterpGivenParams.
 * @param points Cartesian or homogeneous samples.
 * @param axis Prescribed knot space and parameters.
 * @return Curve or no value for an inconsistent system.
 */
template <class Point>
std::optional<Curve> PrescribedCurve(std::span<const Point> points, InterpolationAxis axis) {
    if (points.size() != axis.basis_.Count() || !ValidAxis(axis)) {
        return {};
    }
    auto                net = Samples(points);
    std::vector<double> matrix;
    const auto          degree = axis.basis_.Degree();
    const auto          band   = points.size() > 2 * degree ? degree : degree - 1;
    if (!Detail::SolveAxis<Point>(axis, false, false, band, matrix, net, 1)) {
        return {};
    }
    return Curve::Adopt(Basis(axis.basis_), std::move(net));
}

/**
 * @brief Applies the two tensor solves, keeping U contiguous and the original summation order.
 * @param points U-fast Cartesian or homogeneous grid.
 * @param u U basis and coordinates.
 * @param v V basis and coordinates.
 * @return Completed control net or no value when the system fails.
 */
template <class Point>
std::optional<std::vector<glm::dvec4>>
GridControls(std::span<const Point> points, InterpolationAxis u, InterpolationAxis v) {
    const auto width = u.basis_.Count();
    if (!ValidAxis(u) || !ValidAxis(v) || points.size() / width != v.basis_.Count() ||
        points.size() % width) {
        return {};
    }
    auto                net = Samples(points);
    std::vector<double> matrix;
    if (!Detail::SolveAxis<Point>(u, false, false, u.basis_.Degree() - 1, matrix, net, 1) ||
        !Detail::SolveAxis<Point>(v, false, false, v.basis_.Degree() - 1, matrix, net, width)) {
        return {};
    }
    return net;
}
}

/**
 * @brief Produces the linear interpolation data with the reference endpoint multiplicities.
 * @param points Ordered spatial samples.
 * @param parameters Corresponding unit-domain parameters.
 * @return Knots and unit-weight controls before basis validation.
 */
LinearFit Detail::FitLinear(
    std::span<const glm::dvec3> points,
    std::span<const double>     parameters) {
    if (points.size() < 2 || points.size() != parameters.size()) {
        return {};
    }
    return {AveragedKnots(parameters, 1), Samples(points)};
}

/**
 * @brief Returns the raw linear branch including repeated endpoint knots.
 * @param points Finite ordered samples.
 * @param method Parameter spacing strategy.
 * @return Unchecked knot and control arrays or no value on spacing failure.
 */
std::optional<LinearFit> InterpolateLinear(
    std::span<const glm::dvec3> points,
    Parameterization            method) {
    if (!Fits(points.size(), 1)) {
        return {};
    }
    const auto parameters = CurveParameters(points, method);
    if (!parameters) {
        return {};
    }
    return Detail::FitLinear(points, *parameters);
}

/**
 * @brief Interpolates a sequence with a clamped global spline.
 * @param points Ordered samples.
 * @param degree Polynomial degree.
 * @param method Unit-domain spacing rule.
 * @return Owned curve or no value for invalid or singular data.
 */
std::optional<Curve>
InterpolateCurve(std::span<const glm::dvec3> points, unsigned degree, Parameterization method) {
    if (!Fits(points.size(), degree)) {
        return {};
    }
    if (degree == 1) {
        auto fit = InterpolateLinear(points, method);
        if (!fit) {
            return {};
        }
        auto basis = Basis::Adopt(1, std::move(fit->knots_));
        if (!basis) {
            return {};
        }
        return Curve::Adopt(std::move(*basis), std::move(fit->controls_));
    }
    const auto parameters = CurveParameters(points, method);
    if (!parameters) {
        return {};
    }
    auto basis = Basis::Adopt(degree, AveragedKnots(*parameters, degree));
    if (!basis) {
        return {};
    }
    auto                net = Samples(points);
    std::vector<double> matrix;
    if (!Detail::SolveAxis<glm::dvec3>(
            {*basis, *parameters}, false, false, degree - 1, matrix, net, 1)) {
        return {};
    }
    return Curve::Adopt(std::move(*basis), std::move(net));
}

/**
 * @brief Computes the global interpolating tensor from a rectangular sample grid.
 * @param points U-fast sample grid.
 * @param width U sample count.
 * @param height V sample count.
 * @param uDegree U polynomial degree.
 * @param vDegree V polynomial degree.
 * @param method Spacing rule for both axes.
 * @return Surface or empty handle for invalid or singular data.
 */
Surface InterpolateSurface(
    std::span<const glm::dvec3> points,
    std::size_t                 width,
    std::size_t                 height,
    unsigned                    uDegree,
    unsigned                    vDegree,
    Parameterization            method) {
    if (!Fits(width, uDegree) || !Fits(height, vDegree)) {
        return {};
    }
    const auto parameters = SurfaceParameters(points, width, height, method);
    if (!parameters) {
        return {};
    }
    const auto& [s, t] = *parameters;
    auto u             = Basis::Adopt(uDegree, AveragedKnots(s, uDegree));
    auto v             = Basis::Adopt(vDegree, AveragedKnots(t, vDegree));
    if (!u || !v) {
        return {};
    }
    auto net = GridControls(points, {*u, s}, {*v, t});
    if (!net) {
        return {};
    }
    return Surface::Nurbs(Tensor{
        {std::move(*u), std::move(*v)},
        std::move(*net)
    });
}

/**
 * @brief Interpolates the supplied Cartesian sequence in its native domain.
 * @param points Ordered samples.
 * @param axis Prescribed basis and parameters.
 * @return Interpolating spline or no value on failure.
 */
std::optional<Curve> InterpolateCurveAt(
    std::span<const glm::dvec3> points,
    InterpolationAxis           axis) {
    return PrescribedCurve(points, axis);
}

/**
 * @brief Interpolates Cartesian points using two prescribed spline spaces.
 * @param points Rectangular grid with U varying fastest.
 * @param u U basis and parameters.
 * @param v V basis and parameters.
 * @return Surface or empty handle on failure.
 */
Surface
InterpolateSurfaceAt(std::span<const glm::dvec3> points, InterpolationAxis u, InterpolationAxis v) {
    auto net = GridControls(points, u, v);
    if (!net) {
        return {};
    }
    return Surface::Nurbs(Tensor{
        {u.basis_, v.basis_},
        std::move(*net)
    });
}

/**
 * @brief Interpolates the supplied weighted sequence in its native domain.
 * @param points Ordered samples.
 * @param axis Prescribed basis and parameters.
 * @return Interpolating spline or no value on failure.
 */
std::optional<Curve> InterpolateCurveAt(
    std::span<const glm::dvec4> points,
    InterpolationAxis           axis) {
    return PrescribedCurve(points, axis);
}

/**
 * @brief Interpolates weighted points using two prescribed spline spaces.
 * @param points Rectangular grid with U varying fastest.
 * @param u U basis and parameters.
 * @param v V basis and parameters.
 * @return Surface or empty handle on failure.
 */
Surface
InterpolateSurfaceAt(std::span<const glm::dvec4> points, InterpolationAxis u, InterpolationAxis v) {
    auto net = GridControls(points, u, v);
    if (!net) {
        return {};
    }
    return Surface::Nurbs(Tensor{
        {u.basis_, v.basis_},
        std::move(*net)
    });
}

}
