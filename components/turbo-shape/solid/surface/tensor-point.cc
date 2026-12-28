/**
 * @file tensor-point.cc
 * @brief Evaluates NURBS positions in SMLib basis and control-point order.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#include "tensor-evaluator.h"

#include "solid/nurbs/homogeneous.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace XOS::TS::Solid::Detail {

namespace {
using Row     = std::array<double, 17>;
using Columns = std::array<glm::dvec4, 17>;

/**
 * @brief Computes the active coefficients with division before multiplication.
 * @param space Axis knots and degree.
 * @param t Wrapped parameter.
 * @param weights Active basis values.
 * @param start First contributing control.
 * @return False on invalid input or a knot interval below the N_BasisEval limit.
 */
bool Coefficients(const Basis& space, double t, Row& weights, std::size_t& start) noexcept {
    constexpr double kMinWidth = 1.e-24;
    if (!std::isfinite(t)) {
        return false;
    }
    const auto     range  = space.Range();
    const unsigned degree = space.Degree();
    if (t == range.x || t == range.y) {
        const bool first = t == range.x;
        start            = first ? 0 : space.Count() - degree - 1;
        std::fill_n(weights.begin(), degree + 1, 0.);
        weights[first ? 0 : degree] = 1.;
        return true;
    }
    const auto knots = space.Knots();
    const auto span  = space.Span(t);
    start            = span - degree;
    weights[0]       = 1.;
    for (unsigned k = 1; k <= degree; ++k) {
        double carry = 0.;
        for (unsigned i = 0; i < k; ++i) {
            const double right = knots[span + 1 + i] - t;
            const double left  = t - knots[span + 1 + i - k];
            const double width = right + left;
            if (width < kMinWidth) {
                return false;
            }
            const double value = weights[i];
            weights[i]         = carry + value * (right / width);
            carry              = value * (left / width);
        }
        weights[k] = carry;
    }
    return true;
}

/**
 * @brief Evaluates the degree-one recurrence on its sole span.
 * @param range Active knot interval.
 * @param t Requested parameter.
 * @param values Two local basis values in increasing control order.
 * @return False for a nonfinite parameter or unresolved interior interval.
 */
bool LinearWeights(glm::dvec2 range, double t, Row& values) noexcept {
    if (t == range.x || t == range.y) {
        values[0] = double(t == range.x);
        values[1] = double(t == range.y);
        return true;
    }

    /*
     * Recompute the divisor from the two offsets. Replacing it with the span
     * length or using one minus the other weight changes the last bits.
     */
    const double right = range.y - t, left = t - range.x;
    const double width = right + left;
    if (!std::isfinite(t) || width < 1.e-24) {
        return false;
    }
    values[0] = 0. + right / width;
    values[1] = left / width;
    return true;
}

/**
 * @brief Accumulates each homogeneous V sum in increasing row order.
 * @param net Weighted surface controls.
 * @param x First active U column.
 * @param y First active V row.
 * @param v V coefficients.
 * @param columns Homogeneous intermediate values.
 */
void Contract(
    const Tensor& net,
    std::size_t   x,
    std::size_t   y,
    const Row&    v,
    Columns&      columns) noexcept {
    const auto     stride = net.basis_[0].Count();
    const unsigned width  = net.basis_[0].Degree() + 1;
    std::fill_n(columns.begin(), width, glm::dvec4(0.));
    for (unsigned j = 0; j <= net.basis_[1].Degree(); ++j) {
        const auto* row = net.controls_.data() + (y + j) * stride + x;
        for (unsigned i = 0; i < width; ++i) {
            columns[i] += v[j] * row[i];
        }
    }
}

/**
 * @brief Completes the U sum and projects once using the reciprocal weight.
 * @param columns Homogeneous V sums.
 * @param u U coefficients.
 * @param degree U degree.
 * @param result Cartesian output.
 * @return True for a finite Cartesian point.
 */
bool Project(const Columns& columns, const Row& u, unsigned degree, glm::dvec3& result) noexcept {
    glm::dvec4 sum(0.);
    for (unsigned i = 0; i <= degree; ++i) {
        sum += u[i] * columns[i];
    }
    if (!CanDivide(sum.w)) {
        return false;
    }
    result = glm::dvec3(sum) * (1. / sum.w);
    return Finite(result);
}
}

/**
 * @brief Omits the denominator exactly when the native net has no weights.
 * @param uv Native position.
 * @param result Cartesian point.
 * @return False for an invalid basis or nonfinite result.
 */
bool TensorEvaluator::Position(glm::dvec2 uv, glm::dvec3& result) const noexcept {
    if (!polynomial_) {
        return Position(tensor_, uv, result);
    }
    Row         u, v;
    std::size_t x, y;
    if (!Coefficients(tensor_.basis_[0], uv.x, u, x) ||
        !Coefficients(tensor_.basis_[1], uv.y, v, y)) {
        return false;
    }
    Columns columns;
    Contract(tensor_, x, y, v, columns);
    result = glm::dvec3(0.);
    for (unsigned i = 0; i <= tensor_.basis_[0].Degree(); ++i) {
        result += u[i] * glm::dvec3(columns[i]);
    }
    return Finite(result);
}

/**
 * @brief Evaluates one position without filling the Cartesian pole cache.
 * @param net Weighted surface controls.
 * @param uv Native parameter pair.
 * @param result Cartesian output.
 * @return True for a valid position.
 */
bool TensorEvaluator::Position(const Tensor& net, glm::dvec2 uv, glm::dvec3& result) noexcept {
    Row u, v;

    /*
     * Valid axes have degree at least one. Four poles imply two single
     * linear spans, so both V sums fit in registers without a span search.
     */
    if (net.controls_.size() == 4) {
        if (!LinearWeights(net.basis_[0].Range(), uv.x, u) ||
            !LinearWeights(net.basis_[1].Range(), uv.y, v)) {
            return false;
        }
        Columns block;
        for (unsigned i = 0; i < 2; ++i) {
            block[i] = (glm::dvec4(0.) + v[0] * net.controls_[i]) + v[1] * net.controls_[i + 2];
        }
        return Project(block, u, 1, result);
    }

    std::size_t x, y;
    if (!Coefficients(net.basis_[0], uv.x, u, x) || !Coefficients(net.basis_[1], uv.y, v, y)) {
        return false;
    }
    Columns columns;
    Contract(net, x, y, v, columns);
    return Project(columns, u, net.basis_[0].Degree(), result);
}

/**
 * @brief Caches a tile of U coefficients and the last active block of V sums.
 * @param net Weighted surface controls.
 * @param domain Parameter bounds and seam metadata.
 * @param u Requested columns.
 * @param v Requested rows.
 * @param output Contiguous row-major destination.
 * @return True when every point has been evaluated.
 */
bool TensorEvaluator::Positions(
    const Tensor&           net,
    const ParameterDomain&  domain,
    std::span<const double> u,
    std::span<const double> v,
    std::span<SurfaceJet>   output) noexcept {
    if (u.empty() || v.empty() || output.size() / u.size() != v.size() ||
        output.size() % u.size()) {
        return false;
    }
    constexpr std::size_t          kTile = 64;
    std::array<Row, kTile>         weights;
    std::array<std::size_t, kTile> starts;
    const auto& [a, b] = net.basis_;
    for (std::size_t base = 0; base < u.size(); base += kTile) {
        const auto width = std::min(kTile, u.size() - base);
        for (std::size_t i = 0; i < width; ++i) {
            if (!Coefficients(a, domain.Wrap({u[base + i], 0.}).x, weights[i], starts[i])) {
                return false;
            }
        }
        for (std::size_t j = 0; j < v.size(); ++j) {
            Row         row;
            std::size_t y;
            if (!Coefficients(b, domain.Wrap({0., v[j]}).y, row, y)) {
                return false;
            }
            Columns     columns;
            std::size_t active = a.Count();
            for (std::size_t i = 0; i < width; ++i) {
                if (active != starts[i]) {
                    active = starts[i];
                    Contract(net, active, y, row, columns);
                }
                auto& sample = output[j * u.size() + base + i];
                sample       = {};
                if (!Project(columns, weights[i], a.Degree(), sample.point_)) {
                    return false;
                }
            }
        }
    }
    return true;
}

}
