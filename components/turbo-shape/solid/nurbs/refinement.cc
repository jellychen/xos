/**
 * @file refinement.cc
 * @brief Applies the NLib knot insertion and split coefficients to homogeneous controls.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#include "refinement.h"

#include "basis-rows.h"

#include <algorithm>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace XOS::TS::Solid {

namespace Detail {
namespace {
/**
 * @brief Combines controls in the same operand order as N_Combine2CPts.
 * @param a First homogeneous control.
 * @param b Second homogeneous control.
 * @param w Insertion factor and its complement.
 * @return Blended control including its projective weight.
 */
glm::dvec4 Blend(const glm::dvec4& a, const glm::dvec4& b, glm::dvec2 w) noexcept {
    return w.x * a + w.y * b;
}
}

/**
 * @brief Prepares the insertion coefficients of N_SrfInsertKnot and N_SrfSplit.
 * @param knots Current knot support.
 * @param span Rightmost affected control.
 * @param t Inserted native parameter.
 * @param row Factor row.
 */
void Refinement::Prepare(
    std::span<const double> knots,
    std::size_t             span,
    double                  t,
    unsigned                row) noexcept {
    for (unsigned j = 0; j < degree_; ++j) {
        const auto   i  = span - degree_ + 1 + j;
        const auto   lo = knots[i], hi = knots[i + degree_];
        const double alpha = hi > lo ? (t - lo) / (hi - lo) : 1.;
        factors_[row][j]   = {alpha, 1. - alpha};
    }
}

/**
 * @brief Adds a single knot to the support.
 * @param space Original basis.
 * @param t Knot to add.
 * @return Refined space if supported.
 */
std::optional<Basis> Refinement::Insert(const Basis& space, double t) {
    const auto range = space.Range();
    const auto knots = space.Knots();
    if (!(t >= range.x && t <= range.y)) {
        return {};
    }
    const auto [first, last] = std::equal_range(knots.begin(), knots.end(), t);
    if (std::size_t(last - first) >= space.Degree()) {
        return {};
    }
    first_     = 0;
    degree_    = space.Degree();
    count_     = space.Count() + 1;
    insertion_ = SupportSpan(space, t);
    left_      = 0;
    right_     = 1;
    Prepare(knots, insertion_, t, 0);
    std::vector<double> result;
    result.reserve(knots.size() + 1);
    result.insert(result.end(), knots.begin(), first);
    result.push_back(t);
    result.insert(result.end(), first, knots.end());
    return Basis::Adopt(degree_, std::move(result));
}

/**
 * @brief Clamps the two boundary spans, dropping one exterior control after each insertion.
 * @param space Original basis.
 * @param start First parameter.
 * @param end Last parameter.
 * @return Restricted space if the interval is nonempty and inside the domain.
 */
std::optional<Basis> Refinement::Segment(const Basis& space, double start, double end) {
    const auto range = space.Range();
    if (!(start >= range.x && start < end && end <= range.y)) {
        return {};
    }
    degree_                     = space.Degree();
    first_                      = SupportSpan(space, start) - degree_;
    count_                      = SupportSpan(space, end, true) + 1 - first_;
    insertion_                  = 0;
    left_                       = 0;
    right_                      = 0;
    const auto          support = space.Knots().subspan(first_, count_ + degree_ + 1);
    std::vector<double> knots(support.begin(), support.end());

    /*
     * Only the two end windows can change. Sliding the active support
     * avoids moving every interior control for each additional knot.
     */
    while (knots[1] != start) {
        Prepare(knots, degree_, start, left_++);
        std::move(knots.begin() + 1, knots.begin() + degree_ + 1, knots.begin());
        knots[degree_] = start;
    }
    auto last = knots.begin() + count_;
    while (knots[count_ + degree_ - 1] != end) {
        Prepare(knots, count_ - 1, end, left_ + right_++);
        std::move_backward(last, knots.end() - 1, knots.end());
        *last = end;
    }
    knots.front() = start;
    knots.back()  = end;
    return Basis::Adopt(degree_, std::move(knots));
}

/**
 * @brief Copies the contributing controls once and evaluates each blend in place.
 * @param source Original polygon start.
 * @param target Separate output polygon start.
 * @param stride Control spacing, one for a row or the net width for a column.
 */
void Refinement::Apply(const glm::dvec4* source, glm::dvec4* target, std::size_t stride)
    const noexcept {
    source += first_ * stride;
    const auto prefix = insertion_ ? insertion_ + 1 : count_;
    if (stride == 1) {
        std::copy_n(source, prefix, target);
        if (insertion_) {
            std::copy_n(source + insertion_, count_ - prefix, target + prefix);
        }
    } else {
        for (std::size_t i = 0; i < prefix; ++i) {
            target[i * stride] = source[i * stride];
        }
        for (std::size_t i = prefix; i < count_; ++i) {
            target[i * stride] = source[(i - 1) * stride];
        }
    }

    for (unsigned row = 0; row < left_; ++row) {
        for (unsigned j = 0; j < degree_; ++j) {
            const auto weight = factors_[row][j];
            const auto i      = j * stride;
            target[i]         = Blend(target[i + stride], target[i], weight);
        }
    }
    const auto stop = insertion_ ? insertion_ : count_ - 1;
    for (unsigned row = left_; row < left_ + right_; ++row) {
        for (unsigned j = degree_; j > 0; --j) {
            const auto weight = factors_[row][j - 1];
            const auto i      = (stop - degree_ + j) * stride;
            target[i]         = Blend(target[i], target[i - stride], weight);
        }
    }
}
}

}
