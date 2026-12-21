/**
 * @file interpolation-system.h
 * @brief Shares the packed collocation and solve order across spline interpolation routines.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_INTERPOLATION_SYSTEM_H
#define TS_SOLID_NURBS_INTERPOLATION_SYSTEM_H

#include "band-lu.h"
#include "basis-rows.h"
#include "interpolate.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Assembles identity endpoints, derivative rows and the NL_LEFT interior basis rows.
 * @param axis Target basis and parameters.
 * @param start Include a first derivative at the initial parameter.
 * @param end Include a first derivative at the final parameter.
 * @param band Half bandwidth prescribed by the fitting routine.
 * @param matrix Reusable storage for the packed factors.
 * @return True when all active coefficients fit and the LU decomposition succeeds.
 */
inline bool Collocate(
    InterpolationAxis axis,
    bool              start,
    bool              end,
    std::size_t       band,
    std::span<double> matrix) {
    const auto n = axis.basis_.Count(), width = 2 * band + 1;
    const auto degree = axis.basis_.Degree();
    matrix[band] = matrix[(n - 1) * width + band] = 1.;
    if (start) {
        matrix[width + band - 1] = -1.;
        matrix[width + band]     = 1.;
    }
    if (end) {
        matrix[(n - 2) * width + band]     = -1.;
        matrix[(n - 2) * width + band + 1] = 1.;
    }
    for (std::size_t i = 1 + start; i + 1 + end < n; ++i) {
        const double t     = axis.parameters_[i - start];
        const bool   first = t == axis.parameters_.front(), last = t == axis.parameters_.back();
        const auto   span = first ? degree : last ? n - 1 : axis.basis_.Span(t);
        /*
         * N_FitCrvKnotsAndDeriv places a one-sided quadratic row at offset zero.
         * Check the remaining branches before computing the unsigned offset.
         */
        const bool fixed = degree == 2 && start != end;
        if (!fixed && (span + band < i + degree || span > i + band)) {
            return false;
        }
        const auto offset = fixed ? 0 : band + span - degree - i;
        auto       row    = matrix.subspan(i * width + offset, degree + 1);
        if (first) {
            row.front() = 1.;
        } else if (last) {
            row.back() = 1.;
        } else if (!Detail::CurveWeights(axis.basis_, span, t, row)) {
            return false;
        }
    }
    return Detail::FactorBand(matrix, band);
}

/**
 * @brief Solves one axis in place with the two separately rounded point products.
 * @param axis Interpolation parameters and knot space.
 * @param start Include a first derivative at the initial parameter.
 * @param end Include a first derivative at the final parameter.
 * @param band Half bandwidth.
 * @param scratch Scratch storage reused across the two directions.
 * @param controls U-fast homogeneous output initialized with the samples.
 * @param stride Offset between neighbors on the active axis.
 * @return False when a row or pivot is unusable.
 */
template <class Point>
bool SolveAxis(
    InterpolationAxis     axis,
    bool                  start,
    bool                  end,
    std::size_t           band,
    std::vector<double>&  scratch,
    std::span<glm::dvec4> controls,
    std::size_t           stride) {
    if (axis.basis_.Degree() == 1) {
        return true;
    }
    const auto n = axis.basis_.Count(), width = 2 * band + 1;
    /*
     * A small curve or an endpoint estimation cubic needs no heap storage for the LU.
     * Larger tensor systems reuse the same heap allocation for both axis solves.
     */
    std::array<double, 256> local;
    std::span<double>       matrix;
    if (n * width <= local.size()) {
        matrix = std::span(local).first(n * width);
        std::ranges::fill(matrix, 0.);
    } else {
        scratch.assign(n * width, 0.);
        matrix = scratch;
    }
    if (!Collocate(axis, start, end, band, matrix)) {
        return false;
    }
    for (std::size_t line = 0; line < controls.size() / n; ++line) {
        auto*      first = controls.data() + (stride == 1 ? line * n : line);
        const auto put   = [&](std::size_t i, const Point& value) {
            if constexpr (Point::length() == 3) {
                first[i * stride] = glm::dvec4(value, 1.);
            } else {
                first[i * stride] = value;
            }
        };
        for (std::size_t i = 0; i < n; ++i) {
            const auto* pivot = matrix.data() + i * width + band;
            Point       sum(0.);
            for (auto k = std::min(band, i); k > 0; --k) {
                sum += *(pivot - k) * Point(first[(i - k) * stride]);
            }
            put(i, Point(first[i * stride]) - sum);
        }
        for (std::size_t i = n; i-- > 0;) {
            const auto* pivot = matrix.data() + i * width + band;
            if (!Detail::SafeQuotient(1., *pivot)) {
                return false;
            }
            const double factor = 1. / *pivot;
            Point        sum(0.);
            for (std::size_t k = 1; k <= std::min(band, n - i - 1); ++k) {
                sum += pivot[k] * Point(first[(i + k) * stride]);
            }
            put(i, factor * Point(first[i * stride]) + (-factor) * sum);
        }
    }
    return true;
}

}

#endif
