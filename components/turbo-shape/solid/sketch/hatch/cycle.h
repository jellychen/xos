/**
 * @file cycle.h
 * @brief Expands a bounded dash sequence without cumulative drift.
 * @details C++20 adaptation of SolidCore planar hatching. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_HATCH_CYCLE_H
#define TS_SOLID_SKETCH_HATCH_CYCLE_H

#include "event.h"
#include "frame.h"
#include "phase.h"

namespace XOS::TS::Solid::Detail::Hatch {

/**
 * @brief Exact prefix sums of one bounded repeating dash pattern.
 */
class Cycle {
public:

    /**
     * @brief Checks exact progress throughout a single period.
     * @param dashes Borrowed sequence in drawing order.
     * @param budget Remaining work allowance.
     * @throws Refusal If the period exceeds the exact envelope.
     */
    Cycle(std::span<const double> dashes, Budget& budget);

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
    void Draw(
        const Frame&            frame,
        double                  offset,
        Phase                   phase,
        std::span<const Window> windows,
        Budget&                 budget,
        std::vector<HatchMark>& marks) const;

private:

    /**
     * @brief Borrowed lengths and exact cumulative phase including zero and the full period.
     */
    std::span<const double>                     dashes_;
    std::array<Phase, Hatching::kMaxDashes + 1> prefix_{};

    /**
     * @brief Calculates one translated prefix, sharing the end of consecutive cycles.
     * @param i Prefix index.
     * @param start Current exact cycle start.
     * @param next Next exact cycle start.
     * @param budget Shared work allowance.
     * @return Rounded and enclosed parameter.
     * @throws Refusal If the endpoint cannot be represented.
     */
    [[nodiscard]] Parameter Position(std::size_t i, Phase start, Phase next, Budget& budget) const;
};

}

#endif
