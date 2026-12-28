/**
 * @file repair-plan.h
 * @brief Per-document repair scope and physical opening limit.
 */
#ifndef APP_SR3D_MODEL_REPAIR_PLAN_H
#define APP_SR3D_MODEL_REPAIR_PLAN_H

#include <cstddef>
#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::Sr3d::Detail {

/**
 * @brief A preview request never changes the selection or the input mesh.
 */
struct RepairPlan {
    /**
     * @brief Whole-mesh repair or one of two strictly additive patch operations.
     */
    enum class Scope {
        ALL,
        CURRENT,
        SMALL
    };

    /**
     * @brief Preserve the original one-click workflow until a narrower scope is chosen.
     */
    Scope scope_ = Scope::ALL;

    /**
     * @brief Maximum diameter in hundredths of a millimeter. Zero defers to the smallest
     * measured opening the first time the size control is opened.
     */
    int limit_ = 0;

    /** @brief Largest numeric value with reliable hundredth steps in a float field. */
    static constexpr int kMaxLimit = 10000000;

    /**
     * @brief Compute the first representable threshold containing an opening.
     * @param diameter Longest world chord in millimeters.
     * @return Upper hundredth, accounting for float vertex noise at exact thresholds.
     */
    [[nodiscard]] static int Threshold(double diameter) noexcept {
        if (!std::isfinite(diameter) || diameter <= 0. || diameter > kMaxLimit / 100. + 1.) {
            return kMaxLimit + 1;
        }
        // Noise allowance is always below one percent of a tick. A real oversize
        // opening must never be rounded down just because its label has two decimals.
        const auto noise = std::min(.0001, 4. * std::numeric_limits<float>::epsilon() * diameter);
        return std::max(1, int(std::ceil((diameter - noise) * 100.)));
    }

    /**
     * @brief Compare window snapshots without sharing any state across tabs.
     */
    bool operator==(const RepairPlan&) const = default;

    /**
     * @brief Test one already measured boundary without rounding the world measurement.
     * @param index Site number after sorting for navigation.
     * @param current Focused site, or an out-of-range value if no opening is active.
     * @param diameter Maximum distance between any two rim vertices, in millimeters.
     * @return True for an explicitly requested local fill.
     */
    [[nodiscard]] bool Includes(std::size_t index, std::size_t current, double diameter)
        const noexcept {
        return scope_ == Scope::CURRENT
                   ? index == current
                   : scope_ == Scope::SMALL && limit_ <= kMaxLimit && Threshold(diameter) <= limit_;
    }
};

}
#endif
