/**
 * @file scalar-curve.cc
 * @brief Reads and samples FBX animation curves using the reference loader's interpolation.
 */

#include "scalar-curve.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace XOS::Nerion::Detail::fbx {

/**
 * @brief Evaluate a connected axis at a time shared by other axes.
 * @param time Source time in KTime ticks.
 * @return Interpolated scalar in source units.
 */
double ScalarCurve::Sample(double time) const {
    const auto next = std::ranges::upper_bound(times_, time);
    if (next == times_.begin()) {
        return values_.front();
    }
    if (next == times_.end()) {
        return values_.back();
    }
    const auto right    = static_cast<std::size_t>(next - times_.begin());
    const auto left     = right - 1;
    const auto fraction = (time - static_cast<double>(times_[left])) /
                          (static_cast<double>(times_[right]) - static_cast<double>(times_[left]));
    return std::lerp(values_[left], values_[right], fraction);
}

/**
 * @brief Read numeric samples, preserving the last authored value at each identical tick.
 * @param element Original FBX record.
 * @return Validated scalar curve or an empty curve if no samples are present.
 */
ScalarCurve ReadScalarCurve(const Element& element) {
    const auto* keys   = element.Find("KeyTime");
    const auto* values = element.Find("KeyValueFloat");
    if (!values) {
        values = element.Find("KeyValueDouble");
    }
    ScalarCurve curve{
        keys ? keys->Integers() : std::vector<std::int64_t>{},
        values ? values->Numbers() : std::vector<double>{}};
    if (curve.times_.size() != curve.values_.size() || !std::ranges::is_sorted(curve.times_) ||
        std::ranges::any_of(curve.values_, [](double value) {
            return !std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max();
        })) {
        throw std::invalid_argument("Invalid FBX animation curve samples");
    }

    // KeyTime is integral. Resolve exact duplicates before projecting the times to float seconds.
    std::size_t retained = 0;
    for (std::size_t key = 0; key < curve.times_.size(); ++key) {
        if (retained == 0 || curve.times_[retained - 1] != curve.times_[key]) {
            curve.times_[retained++] = curve.times_[key];
        }
        curve.values_[retained - 1] = curve.values_[key];
    }
    curve.times_.resize(retained);
    curve.values_.resize(retained);
    return curve;
}

}  // namespace XOS::Nerion::Detail::fbx
