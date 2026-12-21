/**
 * @file tensor-reduction.cc
 * @brief Lowers tensor degrees in native strip order with shared junction factors.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "reduction-rule.h"
#include "tensor-budget.h"

#include "solid/surface/surface.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace XOS::TS::Solid {

namespace {
using Pole    = glm::dvec4;
using Polygon = Detail::DegreePolygon;
using Knots   = std::span<const double>;
using Charges = std::array<double, 17>;

/**
 * @brief Stores a temporary knot removal factored for all lines in a Bezier strip.
 */
struct Junction {
    /**
     * @brief First affected span, first left control, central control and right offset.
     */
    std::size_t first_, begin_, center_;
    unsigned    right_;
    bool        paired_;

    /**
     * @brief Inverse insertion multipliers, center weight and span error factors.
     */
    std::array<double, 8>  left_factor_, right_factor_;
    double                 blend_;
    std::array<double, 17> factors_;

    /**
     * @brief Computes the native coefficients and span bounds before visiting any line.
     * @param knots Original knots.
     * @param a Last copy of the active left endpoint.
     * @param b Last copy of the active right endpoint.
     * @param p Original degree.
     * @param missing Temporary copies to remove.
     * @param pass Current removal pass.
     * @param prefix Completed knot prefix of the reduced direction.
     * @param search Native basis peak tolerance.
     */
    void Prepare(
        Knots       knots,
        std::size_t a,
        std::size_t b,
        unsigned    p,
        unsigned    missing,
        unsigned    pass,
        Knots       prefix,
        double      search) noexcept {
        const auto   cursor = prefix.size();
        const double start = knots[a], end = knots[b];
        begin_ = cursor - pass;
        auto i = begin_, j = cursor + pass;
        while (j > i + pass) {
            const auto k     = i - begin_;
            left_factor_[k]  = (end - prefix[i - 1]) / (start - prefix[i - 1]);
            right_factor_[k] = (end - prefix[j - pass - 1]) / (end - start);
            ++i;
            --j;
        }
        center_ = i - 1;
        right_  = unsigned(j - cursor + 1);
        paired_ = j < i + pass;
        first_  = a + missing - pass - (2 * p - pass + 1) / 2;

        /*
         * The surface routine keeps the unit fallback on a failed search.
         * The subsequent Bezier reduction replaces the native error flag.
         */
        std::array<double, 51> storage;
        const auto local = Detail::ReductionWindow(knots, a, b, p, missing, pass, first_, storage);
        Detail::BasisExtrema left, right;
        static_cast<void>(Detail::FindBasisExtrema(local, p, p, search, left));
        const double y = (start - prefix[i - 1]) / (end - prefix[i - 1]);
        if (!paired_) {
            blend_ = y;
            std::copy_n(left.high_.begin(), p + 1, factors_.begin());
            return;
        }
        const double x = (start - prefix[i - 2]) / (end - prefix[i - 2]);
        blend_         = x / (x + y);
        static_cast<void>(Detail::FindBasisExtrema(local, p + 1, p, search, right));
        const double low = blend_ * x, high = (1. - blend_) * (1. - y);
        factors_[0] = std::abs(low * left.high_[0]);
        for (unsigned h = 1; h <= p; ++h) {
            factors_[h] = std::max(
                std::abs(low * left.high_[h] - high * right.low_[h - 1]),
                std::abs(high * right.high_[h - 1] - low * left.low_[h]));
        }
    }

    /**
     * @brief Restores one junction while preserving the first tolerance violation.
     * @param line Reduced control line in the output tensor.
     * @param stride Offset between successive poles of this line.
     * @param segment Reduced polygon of the current interval.
     * @param knots Original knot vector.
     * @param a Last copy of the left endpoint.
     * @param polynomial Whether the original has implicit unit weights.
     * @param charges Rolling native error sums for this line.
     * @param budget Native homogeneous tolerance.
     * @param error Receives the greatest running charge across all strips and lines.
     * @return False on a rejected weight or charge.
     */
    bool Restore(
        Pole*       line,
        std::size_t stride,
        Polygon&    segment,
        Knots       knots,
        std::size_t a,
        bool        polynomial,
        Charges&    charges,
        double      budget,
        double&     error) const noexcept {
        for (auto i = begin_; i <= center_; ++i) {
            const auto k     = i - begin_;
            const auto j     = right_ + center_ - i;
            auto&      left  = line[(i - 1) * stride];
            auto&      right = segment[j];
            left  = Detail::MixRemoval(left_factor_[k], left, line[(i - 2) * stride], polynomial);
            right = Detail::MixRemoval(right_factor_[k], right, segment[j + 1], polynomial);
            if (!polynomial &&
                (left.w < .001 || left.w > 100. || right.w < .001 || right.w > 100.)) {
                return false;
            }
        }
        auto&        left     = line[(center_ - 1) * stride];
        const auto&  right    = segment[right_];
        const double residual = Detail::RemovalResidual(
            paired_ ? left - right
                    : line[center_ * stride] - Detail::MixRemoval(blend_, right, left, polynomial),
            polynomial);
        for (auto h = first_; h <= a; ++h) {
            if (knots[h] == knots[h + 1]) {
                continue;
            }
            auto& charge = charges[h % charges.size()];
            charge += residual * factors_[h - first_];
            error = std::max(error, charge);
            if (charge > budget) {
                return false;
            }
        }
        if (paired_) {
            left = Detail::MixRemoval(blend_, right, left, polynomial);
        }
        return true;
    }
};

/**
 * @brief Lowers one tensor axis without constructing intermediate curve objects.
 * @param net Source tensor, retained on any refusal.
 * @param axis Zero for U, one for V.
 * @param tolerance Remaining native budget.
 * @param polynomial Whether the original surface has implicit unit weights.
 * @param error Receives the greatest charge up to the first refusal.
 * @return Completed net or no value if the native reduction refuses the edit.
 */
std::optional<Tensor>
Lower(const Tensor& net, unsigned axis, double tolerance, bool polynomial, double& error) {
    error             = 0.;
    const auto& space = net.basis_[axis];
    const auto& other = net.basis_[1 - axis];
    const auto  p = space.Degree(), q = p - 1;
    if (p < 2) {
        return {};
    }
    const auto spans = Detail::DegreeSpanCount(space);
    const auto knots = space.Knots();
    const auto lines = other.Count(), count = space.Count() - spans;
    const auto stride = axis ? lines : 1, read = axis ? 1 : space.Count(), write = axis ? 1 : count;
    const double                budget = Detail::TensorBudget(net, polynomial, tolerance);
    const double                search = 1.e-5 * std::abs(knots.back() - knots.front());
    const Detail::ReductionRule rule(p, polynomial);
    std::vector<double>         prefix;
    std::vector<Pole>           result;

    /*
     * Only the leading poles of the next strip and the last degree-sized
     * error window survive between strips. A Bezier tensor needs neither.
     */
    std::array<Pole, 96>       localPoles;
    std::array<Charges, 16>    localErrors;
    std::unique_ptr<Pole[]>    extraPoles;
    std::unique_ptr<Charges[]> extraErrors;
    if (spans > 1 && lines * q > localPoles.size()) {
        extraPoles = std::make_unique_for_overwrite<Pole[]>(lines * q);
    }
    auto*                    saved = extraPoles ? extraPoles.get() : localPoles.data();
    auto*                    sums  = localErrors.data();
    std::array<Junction, 15> junctions;
    std::array<double, 16>   weights;
    Polygon                  current, reduced;
    std::size_t              a = p, cursor = 1;
    unsigned                 previous = 0;
    while (a < space.Count()) {
        auto b = a + 1;
        while (b + 1 < knots.size() && knots[b] == knots[b + 1]) {
            ++b;
        }
        const auto missing = b < space.Count() ? p - unsigned(b - a) : 0u;
        for (unsigned i = 0; i < missing; ++i) {
            weights[i] = (knots[b] - knots[a]) / (knots[a + p - missing + 1 + i] - knots[a]);
        }
        for (unsigned k = 0; k < previous; ++k) {
            junctions[k].Prepare(knots, a, b, p, previous, k, prefix, search);
        }
        if (previous) {
            cursor = junctions[previous - 1].center_;
        }
        const auto begin = previous / 2 + 1;
        if (cursor > count || p - begin > count - cursor) {
            return {};
        }

        /*
         * Preserve strip-major order. The largest residual on refusal
         * depends on which line first exceeds the homogeneous budget.
         */
        for (std::size_t row = 0; row < lines; ++row) {
            const auto* input = net.controls_.data() + row * read;
            for (unsigned i = 0; i < previous; ++i) {
                current[i] = saved[row * q + i];
            }
            for (unsigned i = previous; i <= p; ++i) {
                current[i] = input[(a - p + i) * stride];
            }
            for (unsigned remaining = missing; remaining; --remaining) {
                const auto start = p - remaining + 1;
                for (unsigned i = p; i >= start; --i) {
                    current[i] = Detail::MixRemoval(
                        weights[i - start], current[i], current[i - 1], polynomial);
                }
                saved[row * q + remaining - 1] = current[p];
            }
            const double delta = rule.Lower(current, reduced);
            error              = std::max(error, delta);
            if (delta > budget) {
                return {};
            }
            /*
             * Most tight-budget refusals happen on the first polygon. Wait for
             * its residual before reserving the entire output and charge ring.
             */
            if (result.empty()) {
                prefix.reserve(count + p);
                prefix.resize(p, knots.front());
                result.resize(count * lines);
                if (spans > 1 && lines > localErrors.size()) {
                    extraErrors = std::make_unique_for_overwrite<Charges[]>(lines);
                    sums        = extraErrors.get();
                }
            }
            auto* output = result.data() + row * write;
            if (a == p) {
                output[0] = input[0];
            }
            if (spans > 1) {
                /*
                 * Every nonempty span initializes its own slot before a later
                 * junction revisits it. Empty knot intervals never read a slot.
                 */
                auto& charges               = sums[row];
                charges[a % charges.size()] = delta;
                for (unsigned k = 0; k < previous; ++k) {
                    if (!junctions[k].Restore(
                            output,
                            stride,
                            reduced,
                            knots,
                            a,
                            polynomial,
                            charges,
                            budget,
                            error)) {
                        return {};
                    }
                }
            }
            for (unsigned i = begin; i <= q; ++i) {
                output[(cursor + i - begin) * stride] = reduced[i];
            }
        }
        cursor += p - begin;
        if (a != p) {
            prefix.insert(prefix.end(), q - previous, knots[a]);
        }
        previous = missing;
        a        = b;
    }
    if (cursor != count) {
        return {};
    }
    if (polynomial) {
        for (auto& h : result) {
            h.w = 1.;
        }
    }
    prefix.insert(prefix.end(), p, knots.back());
    auto basis = Basis::Adopt(q, std::move(prefix));
    if (!basis) {
        return {};
    }
    if (axis) {
        return Tensor{
            {other, std::move(*basis)},
            std::move(result)
        };
    }
    return Tensor{
        {std::move(*basis), other},
        std::move(result)
    };
}

/**
 * @brief Restricts native tensor editing to the clamped, continuous input contract.
 * @param net Borrowed input tensor or null for a different form.
 * @param tolerance Requested tolerance.
 * @param polynomial Receives the input weight convention.
 * @return True for a supported positive-weight input and finite nonnegative tolerance.
 */
bool Reducible(const Tensor* net, double tolerance, bool& polynomial) noexcept {
    return net && tolerance >= 0. && std::isfinite(tolerance) &&
           Detail::DegreeSpanCount(net->basis_[0]) && Detail::DegreeSpanCount(net->basis_[1]) &&
           Detail::DegreeWeights(net->controls_, polynomial);
}
}

/**
 * @brief Attempts N_SrfReduceDegree on an immutable tensor.
 * @param axis Zero for U, one for V.
 * @param tolerance Nonnegative native tolerance.
 * @param error Optional maximum charge, zero before the first segment.
 * @return Reduced surface or empty if unsupported or refused.
 */
Surface Surface::ReduceDegreeOnce(unsigned axis, double tolerance, double* error) const {
    double      maximum = 0.;
    bool        polynomial;
    const auto* net = ControlNet();
    Surface     result;
    if (axis < 2 && Reducible(net, tolerance, polynomial)) {
        auto lower = Lower(*net, axis, tolerance, polynomial, maximum);
        if (lower) {
            result = Nurbs(std::move(*lower));
        }
    }
    if (error) {
        *error = maximum;
    }
    return result;
}

/**
 * @brief Alternates axes in N_SrfReduceDegreeToTol order without publishing intermediate nets.
 * @param tolerance Nonnegative native tolerance shared by U and V.
 * @return Last successful surface, original on refusal or empty for invalid input.
 */
Surface Surface::ReduceDegree(double tolerance) const {
    bool        polynomial;
    const auto* source = ControlNet();
    if (!Reducible(source, tolerance, polynomial)) {
        return {};
    }
    std::optional<Tensor> active;
    std::array<bool, 2>   enabled{true, true};
    unsigned              axis  = 0;
    double                spent = 0.;
    while ((enabled[0] || enabled[1]) && spent <= tolerance) {
        double error;
        auto   next = Lower(active ? *active : *source, axis, tolerance - spent, polynomial, error);
        if (next) {
            spent += error;
            active = std::move(next);
        } else {
            enabled[axis] = false;
        }
        if (enabled[1 - axis]) {
            axis = 1 - axis;
        }
    }
    return active ? Nurbs(std::move(*active)) : *this;
}

}
