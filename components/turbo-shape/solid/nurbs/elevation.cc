/**
 * @file elevation.cc
 * @brief Elevates clamped curves and tensor rows in the SMLib order.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "binomial.h"
#include "degree-span.h"

#include "solid/curve/joints.h"
#include "solid/execution.h"
#include "solid/surface/surface.h"

#include <algorithm>
#include <array>
#include <utility>

namespace XOS::TS::Solid {

namespace {
using Pole    = glm::dvec4;
using Polygon = Detail::DegreePolygon;
using Matrix  = std::array<std::array<double, 17>, 17>;

/**
 * @brief Computes the lower half and mirrors its coefficients in both indices.
 * @param p Original degree.
 * @param q Raised degree.
 * @return Bezier elevation coefficients indexed by output and input pole.
 */
Matrix Coefficients(unsigned p, unsigned q) noexcept {
    constexpr auto& kChoose = Detail::kPascal;
    const auto      delta   = q - p;
    Matrix          table{};
    table[0][0] = table[q][p] = 1.;
    for (unsigned i = 1; i <= q / 2; ++i) {
        const double inverse = 1. / kChoose[q][i];
        for (unsigned j = i > delta ? i - delta : 0; j <= std::min(i, p); ++j) {
            const double value = inverse * kChoose[p][j] * kChoose[delta][i - j];
            table[i][j]        = value;
            if (i != q - i) {
                table[q - i][p - j] = value;
            }
        }
    }
    return table;
}

/**
 * @brief Raises each knot multiplicity by the degree increment.
 * @param source Valid clamped space.
 * @param degree Higher degree.
 * @param spans Nonempty span count.
 * @return Enlarged knot space within the kernel storage limit.
 */
std::optional<Basis> RaisedSpace(const Basis& source, unsigned degree, std::size_t spans) {
    const auto delta = degree - source.Degree();
    const auto input = source.Knots();
    const auto count = input.size() + (spans + 1) * delta;
    if (count > (1u << 18)) {
        return {};
    }
    std::vector<double> knots;
    knots.reserve(count);
    for (std::size_t i = 0; i < input.size();) {
        const auto first = i++;
        while (i < input.size() && input[i] == input[first]) {
            ++i;
        }
        knots.insert(knots.end(), i - first + delta, input[i - 1]);
    }
    return Basis::Adopt(degree, std::move(knots));
}

/**
 * @brief Removes the extra knot copies introduced by extraction on the previous interval.
 * @param knots Elevated knots.
 * @param start Left endpoint of the active interval.
 * @param end Right endpoint of the active interval.
 * @param cursor First uncommitted knot index.
 * @param count Number of completed controls.
 * @param previous Previous insertion count.
 * @param degree Raised degree.
 * @param surface Selects the tensor right-hand removal coefficient.
 * @param raised Current elevated Bezier controls.
 * @param out Start of the destination line.
 * @param stride Spacing between adjacent controls.
 */
void Reconcile(
    std::span<const double> knots,
    double                  start,
    double                  end,
    std::size_t             cursor,
    std::size_t             count,
    unsigned                previous,
    unsigned                degree,
    bool                    surface,
    Polygon&                raised,
    Pole*                   out,
    std::size_t             stride) noexcept {
    const auto width = end - start;
    const auto beta  = (end - knots[cursor - 1]) / width;
    for (unsigned pass = 1; pass < previous; ++pass) {
        auto i = cursor - pass - 1, j = cursor + pass - 1;
        for (auto local = pass; j - i > pass; ++i, --j, --local) {
            if (i < count) {
                const double w  = (end - knots[i]) / (start - knots[i]);
                out[i * stride] = w * out[i * stride] + (1. - w) * out[(i - 1) * stride];
            }
            /*
             * Only the retained suffix feeds later output. The discarded prefix of
             * the reference scratch polygon can contain unused uninitialized slots.
             */
            if (local >= previous / 2 + 1) {
                const double w = surface || j - pass <= cursor - degree + previous
                                     ? (end - knots[j - pass]) / width
                                     : beta;
                raised[local]  = w * raised[local] + (1. - w) * raised[local + 1];
            }
        }
    }
}

/**
 * @brief Runs the curve or tensor degree elevation recurrence on one control line.
 * @param source Original basis.
 * @param target Elevated basis.
 * @param table Shared Bezier matrix.
 * @param input First control in the source line.
 * @param out First control in the destination line.
 * @param stride Spacing for both lines.
 * @param surface Use the surface knot removal rule.
 * @param polynomial Preserve implicit unit weights throughout the net.
 */
void ElevateLine(
    const Basis&  source,
    const Basis&  target,
    const Matrix& table,
    const Pole*   input,
    Pole*         out,
    std::size_t   stride,
    bool          surface,
    bool          polynomial) noexcept {
    const auto p = source.Degree(), q = target.Degree(), delta = q - p;
    const auto knots = source.Knots();
    Polygon    current, next, raised;
    for (unsigned i = 0; i <= p; ++i) {
        current[i] = input[i * stride];
    }
    out[0]            = current[0];
    std::size_t count = 1, cursor = q + 1, a = p;
    unsigned    previous = 0;
    while (a < source.Count()) {
        auto b = a + 1;
        while (b + 1 < knots.size() && knots[b] == knots[b + 1]) {
            ++b;
        }
        const unsigned missing = b < source.Count() ? p - unsigned(b - a) : 0;
        const auto     first = previous / 2 + 1, last = q - (missing + 1) / 2;
        if (missing) {
            Detail::SeparateDegreeSpan(knots, a, b, p, missing, current, next);
        }
        for (unsigned i = first; i <= q; ++i) {
            Pole sum(0.);
            for (unsigned j = i > delta ? i - delta : 0; j <= std::min(i, p); ++j) {
                sum += table[i][j] * current[j];
            }
            raised[i] = sum;
        }
        if (previous > 1) {
            Reconcile(
                target.Knots(),
                knots[a],
                knots[b],
                cursor,
                count,
                previous,
                q,
                surface,
                raised,
                out,
                stride);
        }
        if (a != p) {
            cursor += q - previous;
        }
        for (unsigned j = first; j <= last; ++j) {
            out[count++ * stride] = raised[j];
        }
        if (b < source.Count()) {
            std::copy_n(next.begin(), missing, current.begin());
            for (unsigned j = missing; j <= p; ++j) {
                current[j] = input[(b - p + j) * stride];
            }
        }
        previous = missing;
        a        = b;
    }
    if (polynomial) {
        for (std::size_t i = 0; i < count; ++i) {
            out[i * stride].w = 1.;
        }
    }
}

}

/**
 * @brief Applies N_CrvElevateDegree with a single degree increment.
 * @param curve Clamped positive-weight input.
 * @param degree Absolute target degree.
 * @return New control polygon, or no value on invalid input or overflow.
 */
std::optional<Curve> ElevateDegree(const Curve& curve, unsigned degree) {
    const auto& source = curve.Space();
    bool        polynomial;
    if (degree < source.Degree() || degree > 16 ||
        !Detail::DegreeWeights(curve.Controls(), polynomial)) {
        return {};
    }
    const auto spans = Detail::DegreeSpanCount(source);
    if (!spans) {
        return {};
    }
    if (degree == source.Degree()) {
        return curve;
    }
    auto target = RaisedSpace(source, degree, spans);
    if (!target) {
        return {};
    }
    const auto        table = Coefficients(source.Degree(), degree);
    std::vector<Pole> result(target->Count());
    ElevateLine(
        source, *target, table, curve.Controls().data(), result.data(), 1, false, polynomial);
    return Curve::Adopt(std::move(*target), std::move(result));
}

/**
 * @brief Applies N_SrfElevateDegree independently along each selected line.
 * @param axis Zero for U, one for V.
 * @param degree Absolute target degree.
 * @return Immutable tensor surface or an empty handle for unsupported data.
 */
Surface Surface::ElevateDegree(unsigned axis, unsigned degree) const {
    const auto* net = ControlNet();
    bool        polynomial;
    if (!net || axis > 1 || degree > 16 || degree < net->basis_[axis].Degree() ||
        !Detail::DegreeWeights(net->controls_, polynomial)) {
        return {};
    }
    const auto& source = net->basis_[axis];
    const auto& other  = net->basis_[1 - axis];
    const auto  spans  = Detail::DegreeSpanCount(source);
    if (!spans) {
        return {};
    }
    if (degree == source.Degree()) {
        return *this;
    }
    auto       target = RaisedSpace(source, degree, spans);
    const auto lines  = other.Count();
    if (!target || target->Count() > net->controls_.max_size() / lines) {
        return {};
    }
    const auto table  = Coefficients(source.Degree(), degree);
    const auto stride = axis ? lines : 1, read = axis ? 1 : source.Count(),
               write = axis ? 1 : target->Count();
    std::vector<Pole> result(lines * target->Count());
    Detail::ForRows(
        lines,
        std::max<std::size_t>(8, 4096 / target->Count()),
        [&](std::size_t first, std::size_t last) {
            for (auto i = first; i < last; ++i) {
                ElevateLine(
                    source,
                    *target,
                    table,
                    net->controls_.data() + i * read,
                    result.data() + i * write,
                    stride,
                    true,
                    polynomial);
            }
        });
    if (axis == 0) {
        return Nurbs(Tensor{
            {std::move(*target), other},
            std::move(result)
        });
    }
    return Nurbs(Tensor{
        {other, std::move(*target)},
        std::move(result)
    });
}

}
