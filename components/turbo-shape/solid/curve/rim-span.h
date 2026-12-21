/**
 * @file rim-span.h
 * @brief Resolves fitted and native curves into bounded homogeneous spans.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_RIM_SPAN_H
#define TS_SOLID_CURVE_RIM_SPAN_H

#include "rim-gap.h"
#include "rim-interval.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief One oriented boundary segment, borrowing exact input or already refined intervals.
 */
struct RimSpan {
    /**
     * @brief Global parameter limits and independently bounded positive width.
     */
    RimInterval start_, end_, width_;

    /**
     * @brief Original Bezier coefficients, empty on the native path.
     */
    std::span<const glm::dvec4> exact_;

    /**
     * @brief Knot-refined coefficients, empty on the fitted path.
     */
    std::span<const RimPole> refined_;

    /**
     * @brief Read the borrowed controls from the end toward the start.
     */
    bool reverse_;
};

/**
 * @brief Tracks the shared work allowance without consuming a failed debit.
 */
class RimWork {
public:

    /**
     * @brief Binds the caller's remaining allowance.
     * @param remaining Counter valid throughout a single proof.
     */
    explicit RimWork(std::size_t& remaining) noexcept : remaining_(remaining) {
    }

    /**
     * @brief Charges an indivisible arithmetic operation.
     * @param amount Cost of the requested operation.
     * @return True after a successful debit.
     */
    bool Spend(std::size_t amount) noexcept {
        if (amount > remaining_) {
            failure_ = RimStatus::TOO_LARGE;
            return false;
        }
        remaining_ -= amount;
        return true;
    }

    /**
     * @brief Debits a run of individually skipped interval pairs.
     * @param amount Number of disjoint pairs.
     * @return True if every pair was affordable.
     */
    bool Skip(std::size_t amount) noexcept {
        if (Spend(amount)) {
            return true;
        }
        remaining_ = 0;
        return false;
    }

    /**
     * @brief Reports a hard storage limit independently of the caller's allowance.
     * @return Empty set of resolved spans.
     */
    std::vector<RimSpan> Overflow() noexcept {
        failure_ = RimStatus::TOO_LARGE;
        return {};
    }

    /**
     * @brief Constructs a failed comparison without exposing a partial bound.
     * @return Failure reason for an invalid input or exhausted limit.
     */
    [[nodiscard]] RimProof Failure() const noexcept {
        return {failure_};
    }

private:

    /**
     * @brief Shared remaining units.
     */
    std::size_t& remaining_;

    /**
     * @brief Exhaustion overrides the default invalid-geometry error.
     */
    RimStatus failure_ = RimStatus::INVALID;
};

/**
 * @brief Encloses a homogeneous coefficient exactly.
 * @param h Weighted control point.
 * @return Four singleton coordinates.
 */
[[nodiscard]] inline RimPole EncloseRimPole(glm::dvec4 h) noexcept {
    return {RimInterval::At(h.x), RimInterval::At(h.y), RimInterval::At(h.z), RimInterval::At(h.w)};
}

/**
 * @brief Blends adjacent control points with enclosed interpolation weights.
 * @param a First control.
 * @param b Second control.
 * @param left First factor.
 * @param right Second factor.
 * @return Enclosure of the weighted sum.
 */
[[nodiscard]] inline RimPole
BlendRimPoles(const RimPole& a, const RimPole& b, RimInterval left, RimInterval right) noexcept {
    RimPole result;
    for (unsigned j = 0; j < 4; ++j) {
        result[j] = a[j] * left + b[j] * right;
    }
    return result;
}

/**
 * @brief Expands fitted restrictions in logical parameter order.
 * @param pieces Unordered unit-domain Bezier chains.
 * @param reverse Reverse the entire boundary after sorting.
 * @param work Shared validation and proof budget.
 * @return Spans borrowing the fitted curves or an empty result on failure.
 */
[[nodiscard]] std::vector<RimSpan>
FittedSpans(std::span<const RimPiece> pieces, bool reverse, RimWork& work);

/**
 * @brief Converts the native spline to enclosed Bezier spans by knot insertion.
 * @param source Unit-domain native rational spline.
 * @param reverse Reverse the native orientation.
 * @param storage Caller-owned refined controls that must outlive the spans.
 * @param work Shared validation and proof budget.
 * @return Spans borrowing storage or an empty result on failure.
 */
[[nodiscard]] std::vector<RimSpan>
NativeSpans(RationalCurveView source, bool reverse, std::vector<RimPole>& storage, RimWork& work);

}

#endif
