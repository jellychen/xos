/**
 * @file cycle.cc
 * @brief Clips exact repeating phases against certified open windows.
 * @details C++20 adaptation of SolidCore planar hatching. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "cycle.h"

#include <cmath>

namespace XOS::TS::Solid::Detail::Hatch {

namespace {

/**
 * @brief Performs the shared three span endpoint checks.
 * @param window Pair of material contacts.
 * @param budget Shared work allowance.
 * @throws Refusal On uncertain extent or exhaustion.
 */
void CheckWindow(const Window& window, Budget& budget) {
    budget.Work(3);
    Require(window.first.range_.hi_ < window.second.range_.lo_);
}

/**
 * @brief Locates a dot strictly inside one span, never on its boundary.
 * @param window Material interval.
 * @param dot Certified dot location.
 * @param budget Shared work allowance.
 * @return True if the dot should be emitted.
 * @throws Refusal When the dot may touch a boundary.
 */
bool Contains(const Window& window, const Parameter& dot, Budget& budget) {
    budget.Work();
    CheckWindow(window, budget);
    budget.Work(2);
    const auto& start = window.first.range_;
    const auto& end   = window.second.range_;
    if (dot.range_.lo_ > start.hi_ && dot.range_.hi_ < end.lo_) {
        return true;
    }
    budget.Work(2);
    Require(dot.range_.hi_ <= start.lo_ || dot.range_.lo_ >= end.hi_);
    return false;
}

/**
 * @brief Clips a positive dash while keeping rounded outline ends distinct from phase ends.
 * @param window Material interval.
 * @param left Dash start.
 * @param right Dash end.
 * @param budget Shared work allowance.
 * @return An ordered visible interval or no overlap.
 * @throws Refusal When contact order cannot be determined.
 */
std::optional<std::pair<double, double>>
StrokeInterval(const Window& window, Parameter left, Parameter right, Budget& budget) {
    budget.Work(2);
    Require(left.range_.hi_ < right.range_.lo_);
    CheckWindow(window, budget);
    const auto& [start, end] = window;
    budget.Work();
    if (right.range_.hi_ <= start.range_.lo_) {
        return {};
    }
    budget.Work();
    if (left.range_.lo_ >= end.range_.hi_) {
        return {};
    }
    budget.Work();
    if (left.range_.hi_ <= start.range_.lo_) {
        left = start;
    } else {
        budget.Work();
        Require(left.range_.lo_ >= start.range_.hi_);
    }
    budget.Work();
    if (end.range_.hi_ <= right.range_.lo_) {
        right = end;
    } else {
        budget.Work();
        Require(right.range_.hi_ <= end.range_.lo_);
    }
    budget.Work();
    if (left.range_.hi_ >= right.range_.lo_) {
        budget.Work();
        Require(
            left.range_.lo_ == left.range_.hi_ && right.range_.lo_ == right.range_.hi_ &&
            left.range_.lo_ == right.range_.lo_);
        return {};
    }
    budget.Work();
    Require(left.value_ < right.value_);
    return std::pair{left.value_, right.value_};
}
}

/**
 * @brief Checks exact progress throughout a single period.
 * @param dashes Borrowed sequence in drawing order.
 * @param budget Remaining work allowance.
 * @throws Refusal If the period exceeds the exact envelope.
 */
Cycle::Cycle(std::span<const double> dashes, Budget& budget) : dashes_(dashes) {
    budget.Work(2);
    for (std::size_t i = 0; i < dashes.size(); ++i) {
        budget.Work();
        const auto length = Phase::Read(std::abs(dashes[i]), budget);
        prefix_[i + 1]    = prefix_[i].Add(length, budget);
        Require(
            dashes[i] == 0. || prefix_[i] != prefix_[i + 1],
            "dash length loses numeric progress within its cycle");
    }
}

/**
 * @brief Calculates one translated prefix, sharing the end of consecutive cycles.
 * @param i Prefix index.
 * @param start Current exact cycle start.
 * @param next Next exact cycle start.
 * @param budget Shared work allowance.
 * @return Rounded and enclosed parameter.
 * @throws Refusal If the endpoint cannot be represented.
 */
Parameter Cycle::Position(std::size_t i, Phase start, Phase next, Budget& budget) const {
    const auto exact = prefix_[i] == prefix_[dashes_.size()] ? next : start.Add(prefix_[i], budget);
    return exact.Round(budget);
}

/**
 * @brief Expands all open material intervals of one member in order.
 * @param frame Current family frame.
 * @param offset Rounded normal coordinate.
 * @param phase Exact tangent displacement.
 * @param windows Borrowed material spans.
 * @param budget Shared work allowance.
 * @param marks Private candidate output.
 * @throws Refusal On uncertainty or exhaustion.
 */
void Cycle::Draw(
    const Frame&            frame,
    double                  offset,
    Phase                   phase,
    std::span<const Window> windows,
    Budget&                 budget,
    std::vector<HatchMark>& marks) const {
    const auto line = [&](double a, double b) {
        const auto stroke = frame.Stroke(offset, a, b);
        budget.Mark();
        marks.emplace_back(stroke);
    };
    for (const auto& span : windows) {
        budget.Work();
        Require(span.first.value_ < span.second.value_, "invalid clipped span");
        if (dashes_.empty()) {
            line(span.first.value_, span.second.value_);
            continue;
        }
        budget.Work();
        CheckWindow(span, budget);
        const auto period = prefix_[dashes_.size()];
        const auto at     = [&](double x) {
            return Phase::Read(x, budget).Add(phase, budget, true).Floor(period, budget);
        };
        const auto     first = at(span.first.range_.lo_) - 1;
        const auto     last  = at(span.second.range_.hi_) + 1;
        constexpr auto limit = std::int64_t{1} << 52;
        Require(
            first >= -limit && last <= limit && first <= last,
            "hatch line or cycle index is not safely representable");
        budget.Steps(static_cast<std::uint64_t>(last - first + 1) * dashes_.size());

        for (auto j = first; j <= last; ++j) {
            budget.Work();
            const auto   start = phase.Add(period.Times(j, budget), budget);
            const auto   next  = phase.Add(period.Times(j + 1, budget), budget);
            const double high  = next.Round(budget).value_;
            Require(high > start.Round(budget).value_, "dash cycle loses numeric progress");
            for (std::size_t i = 0; i < dashes_.size(); ++i) {
                budget.Work();
                const auto left = Position(i, start, next, budget);
                if (dashes_[i] == 0.) {
                    if (Contains(span, left, budget)) {
                        const auto p = frame.Point(offset, left.value_);
                        budget.Mark();
                        marks.emplace_back(p);
                    }
                    continue;
                }
                const auto right = Position(i + 1, start, next, budget);
                Require(
                    left.value_ < right.value_, "dash or gap loses numeric progress on its line");
                if (dashes_[i] > 0.) {
                    if (const auto ends = StrokeInterval(span, left, right, budget)) {
                        line(ends->first, ends->second);
                    }
                }
            }
        }
    }
}

}
