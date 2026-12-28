/**
 * @file reversal.cc
 * @brief Reverses a NURBS surface in one direction without mutating shared data.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#include "surface.h"

#include "solid/execution.h"
#include "solid/held/proof-definition.h"
#include "solid/nurbs/reverse-knots.h"

#include <algorithm>
#include <iterator>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Permutes whole homogeneous points, retaining contiguous writes in both directions.
 * @param net Valid source whose rows have constant V.
 * @param axis Reverse the points of each row for U or the order of rows for V.
 * @return Owned U-fastest control net.
 */
std::vector<glm::dvec4> ReverseControls(const Tensor& net, unsigned axis) {
    // U-fastest storage makes the selected source row contiguous for both permutations.
    const auto width = net.basis_[0].Count(), height = net.basis_[1].Count();
    const auto row = [&](std::size_t j) {
        return net.controls_.data() + (axis ? height - 1 - j : j) * width;
    };
    std::vector<glm::dvec4> result;
#if !defined(TS_SERIAL)
    // Dispatch only for large nets where the cost of materializing all rows is amortized.
    constexpr std::size_t kParallelPoles = 512 * 1024;
    if (net.controls_.size() >= kParallelPoles) {
        result.resize(net.controls_.size());
        Detail::ForRows(
            height,
            std::max<std::size_t>(1, 32768 / width),
            [&](std::size_t first, std::size_t last) {
                for (auto j = first; j < last; ++j) {
                    const auto* source = row(j);
                    auto*       target = result.data() + j * width;
                    if (axis) {
                        std::copy_n(source, width, target);
                    } else {
                        std::reverse_copy(source, source + width, target);
                    }
                }
            });
        return result;
    }
#endif

    // Construct each row directly in its final allocation without a preceding zero fill.
    result.reserve(net.controls_.size());
    for (std::size_t j = 0; j < height; ++j) {
        const auto* source = row(j);
        if (axis) {
            result.insert(result.end(), source, source + width);
        } else {
            result.insert(
                result.end(),
                std::make_reverse_iterator(source + width),
                std::make_reverse_iterator(source));
        }
    }
    return result;
}
}

/**
 * @brief Preserves the raw N_SrfReverse result before basis validation.
 * @param axis Zero for U, one for V.
 * @return Owned degrees, knots and poles or no value for unsupported input.
 */
std::optional<TensorData> Surface::ReversedData(unsigned axis) const {
    const auto* net = ControlNet();
    if (!net || axis > 1) {
        return {};
    }

    TensorData data;
    const auto free   = net->basis_[1 - axis].Knots();
    data.degrees_     = {net->basis_[0].Degree(), net->basis_[1].Degree()};
    data.knots_[axis] = Detail::ReverseKnots(net->basis_[axis].Knots());
    data.knots_[1 - axis].assign(free.begin(), free.end());
    data.controls_ = ReverseControls(*net, axis);
    return data;
}

/**
 * @brief Validates the edited direction before copying the immutable net.
 * @param axis Zero for U, one for V.
 * @param checked Require consistent support across both directional evaluators.
 * @return Reversed surface with fresh query caches or an empty handle.
 */
Surface Surface::ReverseTensor(unsigned axis, bool checked) const {
    const auto* net = ControlNet();
    if (!net || axis > 1 || (checked && !Detail::MatchingEndSpans(net->basis_[1 - axis]))) {
        return {};
    }
    const auto& source = net->basis_[axis];
    auto        basis  = Detail::ReverseBasis(source, checked);
    if (!basis) {
        return {};
    }

    // Nonclamped active limits may move. Closure is invariant under a pure permutation.
    auto       domain   = domain_;
    const auto range    = basis->Range();
    domain.range_[axis] = range;
    if (domain.period_[axis] > 0.) {
        domain.period_[axis] = range.y - range.x;
    }

    // Recompute closure only if a rounded knot changes the endpoint interpolation rule.
    const bool  changed = basis->IsClamped() != source.IsClamped();
    const auto& free    = net->basis_[1 - axis];
    auto spaces = axis ? std::array{free, std::move(*basis)} : std::array{std::move(*basis), free};
    Tensor result{std::move(spaces), ReverseControls(*net, axis), net->origin_};
    auto   reversed = changed ? Nurbs(std::move(result)) : Surface(std::move(result), domain);
    if (const auto* original = Detail::ProofDefinition::Find(*this)) {
        auto        claim = *original;
        const auto* base  = claim.base_.ControlNet();
        if (base && base->basis_[axis].Range() == source.Range()) {
            claim.base_     = claim.base_.ReversedChecked(axis);
            claim.distance_ = -claim.distance_;
        } else {
            claim.base_ = {};
        }
        return claim.Bind(reversed);
    }
    return reversed;
}

/**
 * @brief Reflects knots and permutes poles as in N_SrfReverse.
 * @param axis Zero for U, one for V.
 * @return Reversed tensor or an empty handle if the basis cannot be represented.
 */
Surface Surface::Reversed(unsigned axis) const {
    return ReverseTensor(axis, false);
}

/**
 * @brief Checks both endpoint supports and the reflected span partition.
 * @param axis Zero for U, one for V.
 * @return Reversed tensor or an empty handle on validation failure.
 */
Surface Surface::ReversedChecked(unsigned axis) const {
    return ReverseTensor(axis, true);
}

}
