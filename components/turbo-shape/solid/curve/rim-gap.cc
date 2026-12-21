/**
 * @file rim-gap.cc
 * @brief Proves full-domain separation bounds on paired rational rims.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "rim-gap.h"

#include "rim-span.h"

#include "solid/nurbs/binomial.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid {

namespace {
using I    = Detail::RimInterval;
using Pole = Detail::RimPole;
using Span = Detail::RimSpan;
using Work = Detail::RimWork;

/**
 * @brief Longest difference polynomial of two supported degree-sixteen curves.
 */
constexpr unsigned kProductSize = 33;

/**
 * @brief Keeps one side of a de Casteljau split in the original row.
 * @param row Active homogeneous controls.
 * @param t Bounded interpolation parameter.
 * @param right Retain the right part when true.
 * @param work Shared proof budget.
 * @return False on a failed debit.
 */
bool Trim(std::span<Pole> row, I t, bool right, Work& work) noexcept {
    if (!work.Spend(8 * row.size() * row.size())) {
        return false;
    }
    const auto other = I::At(1.) - t;
    for (std::size_t level = 1; level < row.size(); ++level) {
        if (right) {
            for (std::size_t j = 0; j < row.size() - level; ++j) {
                row[j] = Detail::BlendRimPoles(row[j], row[j + 1], other, t);
            }
        } else {
            for (auto j = row.size() - 1; j >= level; --j) {
                row[j] = Detail::BlendRimPoles(row[j - 1], row[j], other, t);
            }
        }
    }
    return true;
}

/**
 * @brief Restricts one oriented span to a shared interval using the larger stable divisor.
 * @param span Fitted or native span.
 * @param lo Global start enclosure.
 * @param hi Global end enclosure.
 * @param buffer Local control storage.
 * @param work Shared proof budget.
 * @return Active restricted coefficients or an empty span on failure.
 */
std::span<Pole>
Restrict(const Span& span, I lo, I hi, std::array<Pole, 17>& buffer, Work& work) noexcept {
    auto       a = (lo - span.start_) / span.width_, b = (hi - span.start_) / span.width_;
    const auto n = span.exact_.empty() ? span.refined_.size() : span.exact_.size();
    if (!a.Clip() || !b.Clip() || !work.Spend(n)) {
        return {};
    }
    auto row = std::span(buffer).first(n);
    for (std::size_t j = 0; j < n; ++j) {
        const auto index = span.reverse_ ? n - 1 - j : j;
        row[j] =
            span.exact_.empty() ? span.refined_[index] : Detail::EncloseRimPole(span.exact_[index]);
    }

    const bool high = b.lo_ >= .5;
    if ((!high && a.hi_ >= 1.) || !Trim(row, high ? b : a, !high, work)) {
        return {};
    }
    auto t = high ? a / b : (b - a) / (I::At(1.) - a);
    if (!t.Clip() || !Trim(row, t, high, work)) {
        return {};
    }
    return row;
}

/**
 * @brief Forms the Bernstein product for the difference of two rational spans.
 * @param a First restricted controls.
 * @param b Second restricted controls.
 * @param out Numerator differences and common positive denominator.
 * @param work Shared proof budget.
 * @return False when work is exhausted.
 */
bool Difference(
    std::span<const Pole> a,
    std::span<const Pole> b,
    std::span<Pole>       out,
    Work&                 work) noexcept {
    if (!work.Spend(16 * a.size() * b.size() + 4 * out.size() * out.size())) {
        return false;
    }

    /*
     * Accumulate each diagonal in increasing first-curve index. A single
     * reciprocal interval serves every product on this diagonal.
     */
    const auto p = a.size() - 1, q = b.size() - 1;
    for (std::size_t k = 0; k < out.size(); ++k) {
        const auto denom = Detail::kPascal[p + q][k];
        const auto inv   = I::Out(1. / denom, 1. / denom);
        Pole       sum{};
        for (auto i = k > q ? k - q : 0; i <= std::min(k, p); ++i) {
            const auto j      = k - i;
            const auto factor = I::At(Detail::kPascal[p][i] * Detail::kPascal[q][j]) * inv;
            for (unsigned axis = 0; axis < 3; ++axis) {
                const auto delta = a[i][axis] * b[j][3] - b[j][axis] * a[i][3];
                sum[axis]        = sum[axis] + delta * factor;
            }
            sum[3] = sum[3] + a[i][3] * b[j][3] * factor;
        }
        out[k] = sum;
    }
    return true;
}

/**
 * @brief Encloses the Euclidean norm after projection of a weighted coefficient.
 * @param p Four bounded homogeneous coordinates.
 * @return Finite distance enclosure or no value on invalid division or overflow.
 */
std::optional<I> Distance(const Pole& p) noexcept {
    if (!p[3].Valid() || p[3].lo_ <= 0.) {
        return {};
    }
    const auto inv    = I::Out(1. / p[3].hi_, 1. / p[3].lo_);
    auto       square = I::At(0.);
    for (unsigned j = 0; j < 3; ++j) {
        const auto v = p[j] * inv;
        if (!v.Valid()) {
            return {};
        }
        square = square + v.Square();
    }
    if (!square.Valid()) {
        return {};
    }
    return I::Out(std::sqrt(std::max(0., square.lo_)), std::sqrt(std::max(0., square.hi_)));
}

/**
 * @brief Bounds a rational difference by its control hull, subdividing inconclusive intervals.
 * @param row Difference polynomial, replaced by the left child when subdivided.
 * @param tolerance Positive acceptance limit in model units.
 * @param depth Current subdivision depth.
 * @param work Shared proof budget.
 * @return Certified maximum or the first encountered failure.
 */
RimProof Certify(std::span<Pole> row, double tolerance, unsigned depth, Work& work) noexcept {
    if (!work.Spend(16 * row.size())) {
        return work.Failure();
    }
    double upper = 0.;
    for (std::size_t j = 0; j < row.size(); ++j) {
        const auto gap = Distance(row[j]);
        if (!gap) {
            return {};
        }
        if ((!j || j + 1 == row.size()) && gap->lo_ > tolerance) {
            return {RimStatus::UNRESOLVED};
        }
        upper = std::max(upper, gap->hi_);
    }
    if (upper <= tolerance) {
        return {RimStatus::CERTIFIED, upper};
    }
    if (depth == 12) {
        return {RimStatus::UNRESOLVED};
    }
    if (!work.Spend(8 * row.size() * row.size())) {
        return work.Failure();
    }

    std::array<Pole, kProductSize> right;
    const auto                     half = I::At(.5), other = I::At(1.) - half;
    for (std::size_t level = 0; level < row.size(); ++level) {
        right[row.size() - 1 - level] = row.back();
        for (auto j = row.size() - 1; j > level; --j) {
            row[j] = Detail::BlendRimPoles(row[j - 1], row[j], other, half);
        }
    }
    const auto left = Certify(row, tolerance, depth + 1, work);
    if (!left) {
        return left;
    }
    auto result = Certify(std::span(right).first(row.size()), tolerance, depth + 1, work);
    if (result) {
        result.gap_ = std::max(left.gap_, result.gap_);
    }
    return result;
}

/**
 * @brief Compares overlapping intervals in input order including point contacts.
 * @param first Resolved first boundary.
 * @param second Resolved second boundary.
 * @param tolerance Requested maximum distance.
 * @param work Shared proof budget.
 * @return Largest verified bound or a failure without partial results.
 */
RimProof Compare(
    std::span<const Span> first,
    std::span<const Span> second,
    double                tolerance,
    Work&                 work) noexcept {
    if (second.empty()) {
        return work.Failure();
    }
    const bool reverse = second.front().reverse_;
    const auto at      = [&](std::size_t j) -> const Span& {
        return second[reverse ? second.size() - 1 - j : j];
    };
    bool ordered = true;
    for (std::size_t j = 1; j < second.size(); ++j) {
        if (at(j - 1).end_.hi_ > at(j).end_.hi_ || at(j - 1).start_.lo_ > at(j).start_.lo_) {
            ordered = false;
            break;
        }
    }

    double upper   = 0.;
    bool   overlap = false;
    for (const auto& a : first) {
        /*
         * Binary search is safe only for monotone rounded envelopes.
         * A skipped pair still costs one unit, even at a budget boundary.
         */
        std::size_t begin = 0, end = second.size();
        if (ordered && second.size() > 1) {
            auto high = end;
            while (begin < high) {
                const auto mid = (begin + high) / 2;
                if (at(mid).end_.hi_ < a.start_.lo_) {
                    begin = mid + 1;
                } else {
                    high = mid;
                }
            }
            auto low = begin;
            while (low < end) {
                const auto mid = (low + end) / 2;
                if (at(mid).start_.lo_ <= a.end_.hi_) {
                    low = mid + 1;
                } else {
                    end = mid;
                }
            }
            if (reverse) {
                std::swap(begin, end);
                begin = second.size() - begin;
                end   = second.size() - end;
            }
        }
        if (!work.Skip(begin)) {
            return work.Failure();
        }
        for (const auto& b : second.subspan(begin, end - begin)) {
            if (!work.Spend(1)) {
                return work.Failure();
            }
            const I lo{std::max(a.start_.lo_, b.start_.lo_), std::max(a.start_.hi_, b.start_.hi_)};
            const I hi{std::min(a.end_.lo_, b.end_.lo_), std::min(a.end_.hi_, b.end_.hi_)};
            if (hi.hi_ < lo.lo_) {
                continue;
            }
            overlap = true;
            std::array<Pole, 17> x, y;
            const auto           left = Restrict(a, lo, hi, x, work);
            if (left.empty()) {
                return work.Failure();
            }
            const auto right = Restrict(b, lo, hi, y, work);
            if (right.empty()) {
                return work.Failure();
            }
            std::array<Pole, kProductSize> buffer;
            auto product = std::span(buffer).first(left.size() + right.size() - 1);
            if (!Difference(left, right, product, work)) {
                return work.Failure();
            }
            const auto result = Certify(product, tolerance, 0, work);
            if (!result) {
                return result;
            }
            upper = std::max(upper, result.gap_);
        }
        if (!work.Skip(second.size() - end)) {
            return work.Failure();
        }
    }
    if (!overlap) {
        return {};
    }
    return {RimStatus::CERTIFIED, upper};
}
}

/**
 * @brief Bounds the rational gap over the entire shared unit domain.
 * @param first Fitted restrictions whose intervals partition the unit rim.
 * @param second Complete fitted rim in the other parameterization.
 * @param reversed Reverse the corresponding logical rim before comparing.
 * @param tolerance Positive model-space gap limit at most one.
 * @param work Remaining operation budget, debited even on failure.
 * @return Certified upper bound or a distinct failure status.
 */
RimProof RationalRimGap(
    std::span<const RimPiece> first,
    std::span<const RimPiece> second,
    std::array<bool, 2>       reversed,
    double                    tolerance,
    std::size_t&              work) {
    if (!(tolerance > 0. && tolerance <= 1.)) {
        return {};
    }
    Work       budget(work);
    const auto a = Detail::FittedSpans(first, reversed[0], budget);
    if (a.empty()) {
        return budget.Failure();
    }
    const auto b = Detail::FittedSpans(second, reversed[1], budget);
    return Compare(a, b, tolerance, budget);
}

/**
 * @brief Bounds the rational gap over the entire shared unit domain.
 * @param first Fitted restrictions whose intervals partition the unit rim.
 * @param native Clamped unit-domain curve with at most 512 positive-weight controls.
 * @param reversed Reverse the corresponding logical rim before comparing.
 * @param tolerance Positive model-space gap limit at most one.
 * @param work Remaining operation budget, debited even on failure.
 * @return Certified upper bound or a distinct failure status.
 */
RimProof RationalRimToNativeGap(
    std::span<const RimPiece> first,
    RationalCurveView         native,
    std::array<bool, 2>       reversed,
    double                    tolerance,
    std::size_t&              work) {
    if (!(tolerance > 0. && tolerance <= 1.)) {
        return {};
    }
    Work       budget(work);
    const auto a = Detail::FittedSpans(first, reversed[0], budget);
    if (a.empty()) {
        return budget.Failure();
    }
    std::vector<Pole> storage;
    const auto        b = Detail::NativeSpans(native, reversed[1], storage, budget);
    return Compare(a, b, tolerance, budget);
}

}
