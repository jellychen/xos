/**
 * @file trace-display.cc
 * @brief Use precomputed sRGB quantization boundaries for trace display conversion.
 */

#include "trace-display.h"

#include <array>
#include <cmath>
#include <numeric>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Each linear interval is narrower than one sRGB code step at the maximum slope.
 */
constexpr unsigned kSrgbIntervals = 4096;

/**
 * @brief Lowest byte in an interval and first linear value that rounds to the next byte.
 */
struct TraceSrgbInterval {
    /**
     * @brief Transition within the interval, or a value beyond the display range.
     */
    float boundary_{2};

    /**
     * @brief Encoded byte at the interval start.
     */
    std::uint8_t base_{};
};

/**
 * @brief Evaluate the sRGB transfer curve and round using the existing display convention.
 * @param linear Linear channel in [0, 1].
 * @return Rounded byte.
 */
std::uint8_t ReferenceSrgb(float linear) noexcept {
    const auto srgb =
        linear <= 0.0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
    return static_cast<std::uint8_t>(std::lround(srgb * 255));
}

/**
 * @brief Find the exact float boundary wherever consecutive linear intervals change byte.
 * @return Immutable table including the endpoint at one.
 */
std::array<TraceSrgbInterval, kSrgbIntervals + 1> BuildTraceSrgbIntervals() noexcept {
    std::array<TraceSrgbInterval, kSrgbIntervals + 1> intervals{};
    for (unsigned i = 0; i <= kSrgbIntervals; ++i) {
        intervals[i].base_ = ReferenceSrgb(static_cast<float>(i) / kSrgbIntervals);
    }
    for (unsigned i = 0; i < kSrgbIntervals; ++i) {
        const auto base = intervals[i].base_;
        if (base == intervals[i + 1].base_) {
            continue;
        }
        auto lower = static_cast<float>(i) / kSrgbIntervals;
        auto upper = static_cast<float>(i + 1) / kSrgbIntervals;
        for (auto middle = std::midpoint(lower, upper); middle > lower && middle < upper;
             middle      = std::midpoint(lower, upper)) {
            if (ReferenceSrgb(middle) == base) {
                lower = middle;
            } else {
                upper = middle;
            }
        }
        intervals[i].boundary_ = upper;
    }
    return intervals;
}

}  // namespace

/**
 * @brief Encode a tone-mapped channel with one indexed lookup and one comparison.
 * @param linear Finite display-linear input in [0, 1].
 * @return Rounded sRGB byte.
 */
std::uint8_t EncodeTraceSrgb(float linear) noexcept {
    static const auto intervals = BuildTraceSrgbIntervals();
    const auto&       interval  = intervals[static_cast<unsigned>(linear * kSrgbIntervals)];
    return static_cast<std::uint8_t>(interval.base_ + (linear >= interval.boundary_));
}

}  // namespace XOS::Nerion::Detail
